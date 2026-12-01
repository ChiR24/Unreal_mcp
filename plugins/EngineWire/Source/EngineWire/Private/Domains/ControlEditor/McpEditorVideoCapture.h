// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The state of control_editor video capture (McpEditorVideoCapture.cpp) and the frame, list and encode steps it uses
// (McpEditorVideoCaptureFrames.cpp).

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "FrameGrabber.h"
#include "HAL/PlatformProcess.h"
#include "HAL/ThreadSafeCounter.h"

#include "Slate/SceneViewport.h"

namespace McpVideoCapture {

struct FMcpVideoFramePayload : IFramePayload {
  int32 Index = 0;
  double Seconds = 0.0;
};

/** One capture at a time; owned by the game thread. */
struct FMcpVideoCapture {
  TUniquePtr<FFrameGrabber> Grabber;
  TSharedPtr<FSceneViewport> Viewport;
  FTSTicker::FDelegateHandle Tick;
  FDelegateHandle EndPie;
  FString Name, Dir, VideoPath, FfmpegPath, StopReason;
  double Fps = 30.0, MaxSeconds = 0.0, StartSeconds = 0.0, LastRequest = -1.0, StopSeconds = 0.0;
  int32 Quality = 90, Requested = 0, Written = 0, Failed = 0;
  FIntPoint Size = FIntPoint::ZeroValue;
  TArray<double> Times;  // indexed by frame index; <0 until that frame arrived
  TSharedRef<FThreadSafeCounter> PendingWrites = MakeShared<FThreadSafeCounter>();
  TSharedRef<FThreadSafeCounter> WriteFailures = MakeShared<FThreadSafeCounter>();
  bool bActive = false;
  bool bGameClock = false;  // stamp frames with the play world's clock (a game on a fixed step plays back at game speed)
  // Sound: the main submix of the play world's audio device, recorded from the first frame to the stop.
  bool bAudio = false, bAudioNonRealtime = false;
  uint32 AudioDeviceId = 0;
  // A non-realtime device (-DeterministicAudio) is stepped by the capture: each tick renders exactly the capture clock's
  // advance, so sound and frames share one timeline however slowly the editor runs.
  double AudioClock = 0.0;
  int32 PrevRenderEveryTick = 1;
  FString AudioPath, AudioError;
  double AudioSeconds = 0.0;
  // Encode state, after stop.
  FProcHandle Encoder;
  bool bEncoding = false, bEncoded = false;
  int32 EncoderExit = 0;
  FString EncodeLog, EncodeError;
};

FMcpVideoCapture &Capture();
FString FindFfmpegForMcp(const FString &Given);
FString FramePathForMcp(const FMcpVideoCapture &C, int32 Index);
/** Hand the frames the grabber has read back to worker threads that write them as JPEG. */
void DrainFramesForMcp(FMcpVideoCapture &C);
/** Stop the grabber; with bFlush, draw the play window until the frames already asked for are read. */
void ShutdownGrabberForMcp(FMcpVideoCapture &C, bool bFlush);
/** Frame list with each frame shown until the next one was drawn, so the video plays at the game's real pace. */
bool WriteConcatListForMcp(FMcpVideoCapture &C, int32 &OutFrames, double &OutSeconds);
/** Start recording the main submix of the play world's audio device; false (with OutError) if it has none. */
bool StartAudioForMcp(FMcpVideoCapture &C, UWorld *PlayWorld, double Now, FString &OutError);
/** Render the sound up to Now on the capture clock (non-realtime devices only). */
void TickAudioForMcp(FMcpVideoCapture &C, double Now);
/** Stop the sound recording and write it next to the video as <name>.wav. */
void FinishAudioForMcp(FMcpVideoCapture &C);
void StartEncodeForMcp(FMcpVideoCapture &C);
void PollEncodeForMcp(FMcpVideoCapture &C);

}  // namespace McpVideoCapture
