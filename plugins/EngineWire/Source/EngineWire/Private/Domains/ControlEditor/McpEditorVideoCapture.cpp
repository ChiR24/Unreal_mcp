// Copyright (c) 2025 EngineWire Contributors

// control_editor start_video_capture / stop_video_capture / video_capture_status: a real-time video of the running Play
// In Editor game as the player sees it, widgets included.
//
// The frames come from the play window's back buffer as Slate presents it (FFrameGrabber, the reader the engine's own
// movie capture uses), so every frame is one the game actually drew, with its UMG layer composited, and capturing does
// not force extra draws the way a screenshot does. Each frame carries the wall-clock time it was requested at; frames
// are written as JPEG on worker threads, and the timings go into an ffconcat list so the encoded video keeps the game's
// real pace even when the game draws fewer frames than asked. When ffmpeg is found (ffmpegPath, or on PATH) stopping
// starts an H.264 encode in the background; video_capture_status reports it.

#include "Domains/ControlEditor/McpEditorVideoCapture.h"
#include "Misc/FileHelper.h"
#include "Foundation/BridgeHelpers/Security/McpExternalCommandSettings.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Domains/Play/McpPlaySession.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Viewport/McpScreenshotResample.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IAssetViewport.h"
#include "IImageWrapperModule.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PlayInEditorDataTypes.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace {

TSharedPtr<FSceneViewport> PieSceneViewportForMcp(TSharedPtr<SWindow> &OutWindow) {
  if (!GEditor) return nullptr;
  for (const FWorldContext* ContextHeld : McpHandlerUtils::GetEngineWorldContexts()) {
    const FWorldContext& Context = *ContextHeld;
    if (Context.WorldType != EWorldType::PIE) continue;
    FSlatePlayInEditorInfo *Info = GEditor->SlatePlayInEditorMap.Find(Context.ContextHandle);
    if (!Info) continue;
    TSharedPtr<FSceneViewport> Scene = Info->SlatePlayInEditorWindowViewport;  // play in a new window
    if (!Scene.IsValid()) {
      if (TSharedPtr<IAssetViewport> Dest = Info->DestinationSlateViewport.Pin()) {  // play in a level viewport
        Scene = Dest->GetSharedActiveViewport();
      }
    }
    if (!Scene.IsValid()) continue;
    TSharedPtr<SViewport> Widget = Scene->GetViewportWidget().Pin();
    OutWindow = Widget.IsValid() ? FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef()) : nullptr;
    return Scene;
  }
  return nullptr;
}

// Once the frames are all written (or their 30 s ran out): the frame list, then the encode.
void ListAndEncodeWhenWrittenForMcp(McpVideoCapture::FMcpVideoCapture &C) {
  using namespace McpVideoCapture;
  if (!C.bWriting || (C.PendingWrites->GetValue() > 0 && FPlatformTime::Seconds() < C.WritesDeadline)) return;
  C.bWriting = false;
  int32 Frames = 0;
  double Seconds = 0.0;
  if (WriteConcatListForMcp(C, Frames, Seconds)) {
    StartEncodeForMcp(C);
  } else {
    C.EncodeError = NoPictureForMcp(C);
  }
}

void FinishCaptureForMcp(McpVideoCapture::FMcpVideoCapture &C, const FString &Reason, bool bFlush) {
  using namespace McpVideoCapture;
  if (!C.bActive) return;
  C.bActive = false;
  C.StopReason = Reason;
  C.StopSeconds = McpVideoCapture::ClockForMcp(C);
  ShutdownGrabberForMcp(C, bFlush);
  TickAudioForMcp(C, C.StopSeconds);  // the sound up to the stop, so it is as long as the frames
  FinishAudioForMcp(C);
  if (C.EndPie.IsValid()) {
    FEditorDelegates::EndPIE.Remove(C.EndPie);
    C.EndPie.Reset();
  }
  // The frames are written on worker threads: the ticker lists them and starts the encode once the last is written
  // (30 s at most), so the editor never waits on the disk here.
  C.bWriting = true;
  C.WritesDeadline = FPlatformTime::Seconds() + 30.0;
  ListAndEncodeWhenWrittenForMcp(C);
}

bool TickCaptureForMcp(float) {
  using namespace McpVideoCapture;
  FMcpVideoCapture &C = Capture();
  if (!C.bActive) {
    RecordSilencedForMcp(C, false);
    ListAndEncodeWhenWrittenForMcp(C);
    PollEncodeForMcp(C);
    if (!C.bEncoding && !C.bWriting) {
      C.Tick.Reset();
      return false;
    }
    return true;
  }
  const double Now = McpVideoCapture::ClockForMcp(C);
  if (C.MaxSeconds > 0.0 && Now - C.StartSeconds >= C.MaxSeconds) {
    FinishCaptureForMcp(C, TEXT("durationSeconds reached"), true);
    return true;
  }
  TickAudioForMcp(C, Now);
  if (UWorld *Play = McpHandlerUtils::GetPlayWorld()) C.Texts.Look(*Play);
  if (C.Grabber && C.Grabber->IsCapturingFrames() && (C.LastRequest < 0.0 || Now - C.LastRequest >= 1.0 / C.Fps - 1e-4)) {
    C.LastRequest = Now;
    // Asked for while the window is minimised, a picture would wait and take the first one drawn afterwards: every later
    // picture then stood too early in the video.
    const TSharedPtr<SWindow> Window = PlayWindowForMcp(C);
    if (Window.IsValid() && Window->IsWindowMinimized()) {
      ++C.Undrawn;
    } else {
      TSharedPtr<FMcpVideoFramePayload, ESPMode::ThreadSafe> P = MakeShared<FMcpVideoFramePayload, ESPMode::ThreadSafe>();
      P->Index = C.Requested++;
      P->Seconds = Now;
      C.Times.Add(-1.0);
      C.Grabber->CaptureThisFrame(P);
    }
  }
  DrainFramesForMcp(C);
  return true;
}

}  // namespace

bool HandleVideoCaptureForMcp(UEngineWireSubsystem *Self, const FString &LowerSub, const FString &RequestId,
                              const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  using namespace McpVideoCapture;
  FMcpVideoCapture &C = Capture();
  if (LowerSub == TEXT("video_capture_status")) {
    if (C.Name.IsEmpty()) {
      Self->SendAutomationError(Socket, RequestId, TEXT("No video capture has run in this editor session"),
                                TEXT("NOT_RECORDING"));
      return true;
    }
    TSharedPtr<FJsonObject> R = McpVideoCapture::StatusForMcp(C);
    Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Video capture %s"), *R->GetStringField(TEXT("state"))), R);
    return true;
  }
  if (LowerSub == TEXT("stop_video_capture")) {
    if (!C.bActive) {
      Self->SendAutomationError(Socket, RequestId,
                                C.Name.IsEmpty() ? TEXT("No video capture is running")
                                                 : TEXT("No video capture is running; video_capture_status reports the last one"),
                                TEXT("NOT_RECORDING"));
      return true;
    }
    FinishCaptureForMcp(C, TEXT("stopped"), true);
    TSharedPtr<FJsonObject> R = McpVideoCapture::StatusForMcp(C);
    if (C.Written == 0) {
      Self->SendAutomationResponse(Socket, RequestId, false, TEXT("Video capture stopped: ") + NoPictureForMcp(C), R, TEXT("CAPTURE_FAILED"));
      return true;
    }
    const FString Msg = C.bEncoding || C.bWriting ? TEXT("Video capture stopped; encoding (video_capture_status reports when the video is written)")
                        : C.bEncoded ? TEXT("Video capture stopped and encoded")
                                     : TEXT("Video capture stopped; not encoded: ") + C.EncodeError;
    Self->SendAutomationResponse(Socket, RequestId, true, Msg, R);
    return true;
  }
  if (LowerSub != TEXT("start_video_capture")) return false;

  if (C.bActive || C.bEncoding || C.bWriting) {
    Self->SendAutomationError(Socket, RequestId,
                              C.bActive ? TEXT("A video capture is already running; stop_video_capture stops it")
                                        : TEXT("The last video capture is still encoding; video_capture_status reports when it is done"),
                              TEXT("ALREADY_RECORDING"));
    return true;
  }
  TSharedPtr<SWindow> Window;
  TSharedPtr<FSceneViewport> Scene = PieSceneViewportForMcp(Window);
  if (!Scene.IsValid() || !Window.IsValid() || !Window->IsVisible() || Window->IsWindowMinimized()) {
    Self->SendAutomationError(Socket, RequestId,
                              Scene.IsValid() ? TEXT("The play viewport is not on screen (behind another tab, or its window is minimised), so no frame of it is presented")
                                              : TEXT("A video capture records a running game; start Play In Editor first (control_editor play)"),
                              Scene.IsValid() ? TEXT("CAPTURE_FAILED") : TEXT("NO_ACTIVE_SESSION"));
    return true;
  }
  // A Play made for a video (filmFrameRate) is taken picture by picture, on its own clock.
  const double FilmFps = McpPlaySession::FilmFrameRate();
  double Fps = FilmFps > 0.0 ? FilmFps : 30.0, MaxSeconds = 0.0, Quality = 90.0;
  Payload->TryGetNumberField(TEXT("frameRate"), Fps);
  Payload->TryGetNumberField(TEXT("durationSeconds"), MaxSeconds);
  Payload->TryGetNumberField(TEXT("quality"), Quality);
  if (Fps < 1.0 || Fps > 60.0 || MaxSeconds < 0.0 || MaxSeconds > 4.0 * 3600.0 || Quality < 1.0 || Quality > 100.0) {
    Self->SendAutomationError(Socket, RequestId,
                              TEXT("frameRate must be 1 to 60, durationSeconds 0 (until stopped) to 14400, quality 1 to 100"),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }
  FString Name = McpGetFirstStringField(Payload, {TEXT("filename"), TEXT("name")});
  Name = FPaths::MakeValidFileName(Name.IsEmpty() ? FString::Printf(TEXT("Video_%s"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")))
                                                  : FPaths::GetBaseFilename(Name));
  FString BaseDir, PathError;
  if (!ResolveScreenshotDirectoryForMcp(Payload, FPaths::ProjectSavedDir() / TEXT("VideoCaptures"), BaseDir, PathError)) {
    Self->SendAutomationError(Socket, RequestId, PathError, TEXT("SECURITY_VIOLATION"));
    return true;
  }
  FString Clock = FilmFps > 0.0 ? TEXT("game") : TEXT("wall");
  Payload->TryGetStringField(TEXT("clock"), Clock);
  Clock = Clock.ToLower();
  if (Clock != TEXT("wall") && Clock != TEXT("game")) {
    Self->SendAutomationError(Socket, RequestId, TEXT("clock must be wall or game"), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  FString FfmpegGiven, FfmpegWhy;
  Payload->TryGetStringField(TEXT("ffmpegPath"), FfmpegGiven);
  // A path with no file there is a wrong argument, said as such before the encoder rules are weighed (they refused it
  // as a security violation, "No file at").
  const FString Ffmpeg = FindFfmpegForMcp(FfmpegGiven);
  if (!FfmpegGiven.IsEmpty() && Ffmpeg.IsEmpty()) {
    Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("ffmpegPath '%s' is not a file"), *FfmpegGiven),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }
  // The encoder is run when the capture stops: it is held to what an encoder setting may name (an ffmpeg, bare on PATH
  // or a file outside the project), as Movie Render Queue's encoder path is.
  if (!FfmpegGiven.IsEmpty() &&
      !McpExternalCommandSettings::PermitsWrite(McpExternalCommandSettings::CommandLineEncoderSettingsPath(), TEXT("ExecutablePath"), FfmpegGiven, FfmpegWhy)) {
    Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("ffmpegPath '%s' is refused: %s"), *FfmpegGiven, *FfmpegWhy), TEXT("SECURITY_VIOLATION"));
    return true;
  }
  // The frames folder is emptied for this capture only when an earlier capture made it (its marker, or its
  // frames.ffconcat): any other folder of that name is the user's and is refused, never deleted.
  const FString Dir = FPaths::ConvertRelativePathToFull(BaseDir / Name);
  const FString Marker = Dir / TEXT(".enginewire-capture");
  if (IFileManager::Get().DirectoryExists(*Dir)) {
    if (!IFileManager::Get().FileExists(*Marker) && !IFileManager::Get().FileExists(*(Dir / TEXT("frames.ffconcat")))) {
      Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is a folder no capture made; it is left as it is: pick another filename or path."), *Dir),
                                TEXT("NAME_TAKEN"));
      return true;
    }
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
  }
  if (!IFileManager::Get().MakeDirectory(*Dir, true) || !FFileHelper::SaveStringToFile(TEXT("EngineWire start_video_capture frames"), *Marker)) {
    Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not create %s"), *Dir), TEXT("CAPTURE_FAILED"));
    return true;
  }
  bool bAudio = false;
  Payload->TryGetBoolField(TEXT("audio"), bAudio);
  FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));

  // The ticker of the last capture may still be registered (it unregisters on its next tick): keep it as this one's.
  const FTSTicker::FDelegateHandle Ticker = C.Tick;
  RecordSilencedForMcp(C, false);
  C = FMcpVideoCapture();
  C.Tick = Ticker;
  C.Name = Name;
  C.Dir = Dir;
  C.VideoPath = FPaths::ConvertRelativePathToFull(BaseDir / (Name + TEXT(".mp4")));
  C.FfmpegPath = Ffmpeg;
  C.Fps = Fps;
  C.MaxSeconds = MaxSeconds;
  C.Quality = FMath::RoundToInt(Quality);
  C.Viewport = Scene;
  C.Grabber = MakeUnique<FFrameGrabber>(Scene.ToSharedRef(), Scene->GetSize());
  C.Grabber->StartCapturingFrames();
  C.bGameClock = Clock == TEXT("game");
  C.StartSeconds = McpVideoCapture::ClockForMcp(C);
  if (bAudio) {
    FString AudioError;
    if (!StartAudioForMcp(C, McpHandlerUtils::GetPlayWorld(), C.StartSeconds, AudioError)) {
      C.Grabber->StopCapturingFrames();
      C.Grabber->Shutdown();
      C = FMcpVideoCapture();
      C.Tick = Ticker;
      Self->SendAutomationError(Socket, RequestId, AudioError, TEXT("AUDIO_UNAVAILABLE"));
      return true;
    }
  }
  C.bActive = true;
  // Ending play takes the play window and its viewport away: finish with the frames already read.
  C.EndPie = FEditorDelegates::EndPIE.AddLambda([](const bool) { FinishCaptureForMcp(Capture(), TEXT("play ended"), false); });
  if (!C.Tick.IsValid()) C.Tick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickCaptureForMcp), 0.0f);

  TSharedPtr<FJsonObject> R = McpVideoCapture::StatusForMcp(C);
  R->SetStringField(TEXT("videoPath"), C.VideoPath);
  R->SetStringField(TEXT("ffmpeg"), Ffmpeg.IsEmpty() ? TEXT("not found: frames only") : Ffmpeg);
  Self->SendAutomationResponse(Socket, RequestId, true,
                               FString::Printf(TEXT("Recording the play view at up to %.0f fps to %s"), Fps, *Dir), R);
  return true;
}
