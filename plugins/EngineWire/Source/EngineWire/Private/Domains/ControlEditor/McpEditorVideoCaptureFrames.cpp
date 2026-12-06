// Copyright (c) 2025 EngineWire Contributors

// Frame readback, JPEG writing, the ffconcat timing list and the ffmpeg encode for control_editor video capture.

#include "Domains/ControlEditor/McpEditorVideoCapture.h"

#include "Async/Async.h"
#include "Audio.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "SampleBuffer.h"
#include "Sound/SampleBufferIO.h"
#include "Framework/Application/SlateApplication.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace McpVideoCapture {

FMcpVideoCapture &Capture() {
  static FMcpVideoCapture Instance;
  return Instance;
}

FString FindFfmpegForMcp(const FString &Given) {
#if PLATFORM_WINDOWS
  const TCHAR *Sep = TEXT(";");
#else
  const TCHAR *Sep = TEXT(":");
#endif
  // A path names its file; a bare name (ffmpeg, ffmpeg.exe) is looked up on PATH, as the encoder setting takes it.
  const bool bBare = !Given.Contains(TEXT("/")) && !Given.Contains(TEXT("\\"));
  if (!Given.IsEmpty() && !bBare) return FPaths::FileExists(Given) ? Given : FString();
#if PLATFORM_WINDOWS
  const FString Exe = Given.IsEmpty() ? FString(TEXT("ffmpeg.exe")) : FPaths::GetExtension(Given).IsEmpty() ? Given + TEXT(".exe") : Given;
#else
  const FString Exe = Given.IsEmpty() ? FString(TEXT("ffmpeg")) : Given;
#endif
  TArray<FString> Dirs;
  FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")).ParseIntoArray(Dirs, Sep, true);
  for (const FString &D : Dirs) {
    const FString Candidate = FPaths::Combine(D, Exe);
    if (FPaths::FileExists(Candidate)) return Candidate;
  }
  return FString();
}

FString FramePathForMcp(const FMcpVideoCapture &C, int32 Index) {
  return C.Dir / FString::Printf(TEXT("frame_%06d.jpg"), Index);
}

void DrainFramesForMcp(FMcpVideoCapture &C) {
  if (!C.Grabber) return;
  TArray<FCapturedFrameData> Frames = C.Grabber->GetCapturedFrames();
  for (FCapturedFrameData &Frame : Frames) {
    const FMcpVideoFramePayload *P = Frame.GetPayload<FMcpVideoFramePayload>();
    if (!P || Frame.ColorBuffer.Num() < Frame.BufferSize.X * Frame.BufferSize.Y) {
      ++C.Failed;
      continue;
    }
    if (C.Times.IsValidIndex(P->Index)) C.Times[P->Index] = P->Seconds;
    C.Size = Frame.BufferSize;
    ++C.Written;
    C.PendingWrites->Increment();
    const FString Path = FramePathForMcp(C, P->Index);
    const int32 Quality = C.Quality;
    TSharedRef<FThreadSafeCounter> Pending = C.PendingWrites, Failures = C.WriteFailures;
    Async(EAsyncExecution::ThreadPool,
          [Pixels = MoveTemp(Frame.ColorBuffer), Size = Frame.BufferSize, Path, Quality, Pending, Failures]() mutable {
            IImageWrapperModule &Images = FModuleManager::GetModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
            TSharedPtr<IImageWrapper> Jpeg = Images.CreateImageWrapper(EImageFormat::JPEG);
            for (FColor &Px : Pixels) Px.A = 255;
            bool bOk = Jpeg.IsValid() &&
                       Jpeg->SetRaw(Pixels.GetData(), int64(Pixels.Num()) * 4, Size.X, Size.Y, ERGBFormat::BGRA, 8);
            if (bOk) {
              const TArray64<uint8> &Bytes = Jpeg->GetCompressed(Quality);
              bOk = Bytes.Num() > 0 && FFileHelper::SaveArrayToFile(Bytes, *Path);
            }
            if (!bOk) Failures->Increment();
            Pending->Decrement();
          });
  }
}

void ShutdownGrabberForMcp(FMcpVideoCapture &C, bool bFlush) {
  if (!C.Grabber) return;
  if (C.Grabber->IsCapturingFrames()) C.Grabber->StopCapturingFrames();
  // Frames already requested are read back on the window's next presents; draw it a few times so they arrive.
  TSharedPtr<SWindow> Window;
  for (int32 Pass = 0; bFlush && Pass < 8 && C.Grabber->HasOutstandingFrames(); ++Pass) {
    if (C.Viewport.IsValid()) {
      TSharedPtr<SViewport> Widget = C.Viewport->GetViewportWidget().Pin();
      Window = Widget.IsValid() ? FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef()) : nullptr;
    }
    if (!Window.IsValid()) break;
    FSlateApplication::Get().ForceRedrawWindow(Window.ToSharedRef());
    FlushRenderingCommands();
    DrainFramesForMcp(C);
  }
  DrainFramesForMcp(C);
  C.Grabber->Shutdown();
  FlushRenderingCommands();
  DrainFramesForMcp(C);
  C.Grabber.Reset();
  C.Viewport.Reset();
}

bool WriteConcatListForMcp(FMcpVideoCapture &C, int32 &OutFrames, double &OutSeconds) {
  TArray<int32> Have;
  for (int32 i = 0; i < C.Times.Num(); ++i) {
    if (C.Times[i] >= 0.0 && FPaths::FileExists(FramePathForMcp(C, i))) Have.Add(i);
  }
  OutFrames = Have.Num();
  OutSeconds = 0.0;
  if (Have.Num() == 0) return false;
  FString List = TEXT("ffconcat version 1.0\n");
  for (int32 k = 0; k < Have.Num(); ++k) {
    const double Next = k + 1 < Have.Num() ? C.Times[Have[k + 1]] : C.StopSeconds;
    const double Duration = FMath::Max(Next - C.Times[Have[k]], 1.0 / 240.0);
    OutSeconds += Duration;
    List += FString::Printf(TEXT("file 'frame_%06d.jpg'\nduration %.4f\n"), Have[k], Duration);
  }
  // The concat demuxer drops the last duration unless the last file is listed again.
  List += FString::Printf(TEXT("file 'frame_%06d.jpg'\n"), Have.Last());
  return FFileHelper::SaveStringToFile(List, *(C.Dir / TEXT("frames.ffconcat")));
}

namespace {
Audio::FMixerDevice *MixerForMcp(uint32 DeviceId) {
  FAudioDeviceManager *Manager = FAudioDeviceManager::Get();
  FAudioDevice *Device = Manager ? Manager->GetAudioDeviceRaw(DeviceId) : nullptr;
  // Every UE5 audio device is an audio mixer device (the engine's own GetAudioMixerDeviceFromWorldContext casts the same way).
  return Device ? static_cast<Audio::FMixerDevice *>(Device) : nullptr;
}
Audio::FMixerPlatformNonRealtime *NonRealtimeForMcp(uint32 DeviceId) {
  Audio::FMixerDevice *Mixer = MixerForMcp(DeviceId);
  Audio::IAudioMixerPlatformInterface *Platform = Mixer ? Mixer->GetAudioMixerPlatform() : nullptr;
  // The non-realtime platform is the only one that reports IsNonRealtime (Movie Render Queue casts the same way).
  return Platform && Platform->IsNonRealtime() ? static_cast<Audio::FMixerPlatformNonRealtime *>(Platform) : nullptr;
}

IConsoleVariable *RenderEveryTickForMcp() { return IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick")); }
}  // namespace

void TickAudioForMcp(FMcpVideoCapture &C, double Now) {
  if (!C.bAudio || !C.bAudioNonRealtime) return;
  const double Step = Now - C.AudioClock;
  if (Step <= 0.0) return;
  if (Audio::FMixerPlatformNonRealtime *Nrt = NonRealtimeForMcp(C.AudioDeviceId)) Nrt->RenderAudio(Step);
  C.AudioClock = Now;
}

bool StartAudioForMcp(FMcpVideoCapture &C, UWorld *PlayWorld, double Now, FString &OutError) {
  FAudioDevice *Device = PlayWorld ? PlayWorld->GetAudioDeviceRaw() : nullptr;
  if (!Device) {
    OutError = TEXT("The play world has no audio device (audio is off, for example with -nosound), so there is no sound to record");
    return false;
  }
  C.AudioDeviceId = Device->DeviceID;
  // A realtime device renders sound on wall time, a non-realtime one (-DeterministicAudio) on the game's own steps.
  C.bAudioNonRealtime = NonRealtimeForMcp(C.AudioDeviceId) != nullptr;
  if (C.bAudioNonRealtime) {
    // By itself the non-realtime renderer renders a fixed slice every engine tick (the delta it saw when it opened),
    // which drifts from the game: step it from the capture's ticker instead, as Movie Render Queue does.
    if (IConsoleVariable *Cvar = RenderEveryTickForMcp()) {
      C.PrevRenderEveryTick = Cvar->GetInt();
      Cvar->Set(0, ECVF_SetByConsole);
    }
    C.AudioClock = Now;
  }
  // The duration only reserves the buffer (FMixerSubmix::OnStartRecordingOutput): recording runs on past it to the stop.
  static_cast<Audio::FMixerDevice *>(Device)->StartRecording(nullptr, C.MaxSeconds > 0.0 ? float(C.MaxSeconds) : 600.0f);
  C.bAudio = true;
  return true;
}

void FinishAudioForMcp(FMcpVideoCapture &C) {
  if (!C.bAudio) return;
  C.bAudio = false;
  if (C.bAudioNonRealtime) {
    if (IConsoleVariable *Cvar = RenderEveryTickForMcp()) Cvar->Set(C.PrevRenderEveryTick, ECVF_SetByConsole);
  }
  Audio::FMixerDevice *Mixer = MixerForMcp(C.AudioDeviceId);
  if (!Mixer) {
    C.AudioError = TEXT("the audio device closed before the recording was stopped");
    return;
  }
  float Channels = 0.f, SampleRate = 0.f;
  Audio::FAlignedFloatBuffer &Recorded = Mixer->StopRecording(nullptr, Channels, SampleRate);
  if (Recorded.Num() == 0 || Channels < 1.f || SampleRate <= 0.f) {
    C.AudioError = TEXT("the audio device rendered no sound while recording");
    return;
  }
  const Audio::TSampleBuffer<int16> Buffer(Recorded, int32(Channels), int32(SampleRate));
  C.AudioSeconds = Buffer.GetSampleDuration();
  FString Written;
#if MCP_HAS_SOUND_WAVE_SYNC_WAV_WRITE
  Audio::FSoundWavePCMWriter Writer;
  const bool bWritten = Writer.SynchronouslyWriteToWavFile(Buffer, C.Name, FPaths::GetPath(C.VideoPath), &Written);
#else
  // The engine writes WAV files only asynchronously here: the same file (16-bit PCM, <name>.wav beside the video)
  // serialized with its RIFF header and saved now.
  Written = FPaths::Combine(FPaths::GetPath(C.VideoPath), C.Name + TEXT(".wav"));
  TArray<uint8> Wave;
  SerializeWaveFile(Wave, reinterpret_cast<const uint8 *>(Buffer.GetData()), Buffer.GetNumSamples() * int32(sizeof(int16)), Buffer.GetNumChannels(), Buffer.GetSampleRate());
  const bool bWritten = FFileHelper::SaveArrayToFile(Wave, *Written);
#endif
  if (!bWritten || !FPaths::FileExists(Written)) {
    C.AudioError = TEXT("the sound could not be written as a WAV file");
    return;
  }
  C.AudioPath = Written;
}

void StartEncodeForMcp(FMcpVideoCapture &C) {
  C.bEncoding = C.bEncoded = false;
  C.EncodeError.Reset();
  if (C.FfmpegPath.IsEmpty()) {
    C.EncodeError = TEXT("ffmpeg was not found (pass ffmpegPath, or put ffmpeg on PATH); the frames and frames.ffconcat "
                         "are in the capture folder, ready to encode");
    return;
  }
  const int32 OutFps = FMath::Clamp(FMath::RoundToInt(C.Fps), 1, 60);
  // With sound, the WAV starts on the first frame's tick: mux it as the video's audio track.
  const FString AudioIn = C.AudioPath.IsEmpty() ? FString() : FString::Printf(TEXT("-i \"%s\" "), *C.AudioPath);
  const FString AudioOut = C.AudioPath.IsEmpty() ? FString() : TEXT("-map 0:v -map 1:a -c:a aac -b:a 192k ");
  const FString Args = FString::Printf(
      TEXT("-y -hide_banner -loglevel error -f concat -safe 0 -i \"%s\" %s-vf \"fps=%d,scale=trunc(iw/2)*2:trunc(ih/2)*2,format=yuv420p\" "
           "%s-c:v libx264 -preset veryfast -crf 23 -movflags +faststart \"%s\""),
      *(C.Dir / TEXT("frames.ffconcat")), *AudioIn, OutFps, *AudioOut, *C.VideoPath);
  C.EncodeLog = C.FfmpegPath + TEXT(" ") + Args;
  C.Encoder = FPlatformProcess::CreateProc(*C.FfmpegPath, *Args, false, true, true, nullptr, 0, *C.Dir, nullptr);
  if (!C.Encoder.IsValid()) {
    C.EncodeError = TEXT("ffmpeg could not be started");
    return;
  }
  C.bEncoding = true;
}

void PollEncodeForMcp(FMcpVideoCapture &C) {
  if (!C.bEncoding || FPlatformProcess::IsProcRunning(C.Encoder)) return;
  FPlatformProcess::GetProcReturnCode(C.Encoder, &C.EncoderExit);
  FPlatformProcess::CloseProc(C.Encoder);
  C.bEncoding = false;
  C.bEncoded = C.EncoderExit == 0 && FPaths::FileExists(C.VideoPath);
  if (!C.bEncoded) C.EncodeError = FString::Printf(TEXT("ffmpeg exited with code %d"), C.EncoderExit);
}

/** Seconds on the capture's clock: wall time, or the play world's real-time clock, which a fixed step advances. */
double ClockForMcp(const FMcpVideoCapture &C) {
  if (C.bGameClock) {
    if (UWorld *World = GEditor ? GEditor->PlayWorld.Get() : nullptr) return World->GetRealTimeSeconds();
  }
  return FPlatformTime::Seconds();
}

TSharedPtr<FJsonObject> StatusForMcp(FMcpVideoCapture &C) {
  PollEncodeForMcp(C);
  TSharedPtr<FJsonObject> R = McpHandlerUtils::CreateResultObject();
  R->SetStringField(TEXT("state"), C.bActive ? TEXT("recording") : C.bEncoding || C.bWriting ? TEXT("encoding") : TEXT("stopped"));
  R->SetStringField(TEXT("name"), C.Name);
  R->SetStringField(TEXT("frameDirectory"), C.Dir);
  const double End = C.bActive ? ClockForMcp(C) : C.StopSeconds;
  const double Elapsed = C.StartSeconds > 0.0 ? End - C.StartSeconds : 0.0;
  R->SetNumberField(TEXT("seconds"), Elapsed);
  R->SetNumberField(TEXT("framesRequested"), C.Requested);
  R->SetNumberField(TEXT("framesCaptured"), C.Written);
  R->SetNumberField(TEXT("framesFailed"), C.Failed + C.WriteFailures->GetValue());
  R->SetNumberField(TEXT("averageFps"), Elapsed > 0.0 ? C.Written / Elapsed : 0.0);
  R->SetNumberField(TEXT("targetFps"), C.Fps);
  R->SetStringField(TEXT("clock"), C.bGameClock ? TEXT("game") : TEXT("wall"));
  R->SetNumberField(TEXT("width"), C.Size.X);
  R->SetNumberField(TEXT("height"), C.Size.Y);
  if (!C.StopReason.IsEmpty() && !C.bActive) R->SetStringField(TEXT("stopReason"), C.StopReason);
  if (C.bAudio || !C.AudioPath.IsEmpty() || !C.AudioError.IsEmpty()) {
    R->SetStringField(TEXT("audioClock"), C.bAudioNonRealtime ? TEXT("game") : TEXT("wall"));
    if (!C.AudioPath.IsEmpty()) R->SetStringField(TEXT("audioPath"), C.AudioPath);
    if (C.AudioSeconds > 0.0) R->SetNumberField(TEXT("audioSeconds"), C.AudioSeconds);
    if (!C.AudioError.IsEmpty()) R->SetStringField(TEXT("audioError"), C.AudioError);
  }
  if (!C.bActive) {
    R->SetStringField(TEXT("videoPath"), C.bEncoded ? C.VideoPath : FString());
    R->SetBoolField(TEXT("encoded"), C.bEncoded);
    if (!C.EncodeLog.IsEmpty()) R->SetStringField(TEXT("encodeCommand"), C.EncodeLog);
    if (!C.EncodeError.IsEmpty() && !C.bEncoding && !C.bWriting) R->SetStringField(TEXT("encodeError"), C.EncodeError);
  }
  return R;
}

}  // namespace McpVideoCapture
