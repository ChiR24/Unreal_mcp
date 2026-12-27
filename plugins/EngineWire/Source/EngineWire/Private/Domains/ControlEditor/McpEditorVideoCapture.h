// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The state of control_editor video capture (McpEditorVideoCapture.cpp) and the frame, list and encode steps it uses
// (McpEditorVideoCaptureFrames.cpp; the sound in Video/McpEditorVideoAudio.cpp).

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Domains/Play/Through/McpTextWatch.h"
#include "FrameGrabber.h"
#include "HAL/PlatformProcess.h"
#include "HAL/ThreadSafeCounter.h"

#include "Slate/SceneViewport.h"

class FJsonObject;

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
  int32 Undrawn = 0;  // pictures due while the play window was minimised: the engine draws no minimised window
  FIntPoint Size = FIntPoint::ZeroValue;
  TArray<double> Times;  // indexed by frame index; <0 until that frame arrived
  TSharedRef<FThreadSafeCounter> PendingWrites = MakeShared<FThreadSafeCounter>();
  TSharedRef<FThreadSafeCounter> WriteFailures = MakeShared<FThreadSafeCounter>();
  bool bActive = false;
  bool bGameClock = false;  // stamp frames with the play world's clock (a game on a fixed step plays back at game speed)
  TWeakObjectPtr<UWorld> ClockWorld;  // the level that clock was read from last, its zero on the capture's clock, and what it said
  double ClockZero = 0.0, ClockNow = 0.0;
  McpTextWatch::FWatch Texts;  // that came up while it was filmed
  // Sound: the main submix of the play world's audio device, taken from the first frame to the stop.
  bool bAudio = false, bAudioNonRealtime = false;
  TSharedPtr<class FMcpSoundTape, ESPMode::ThreadSafe> Tape;
  uint32 AudioDeviceId = 0;
  // A non-realtime device (a Play with filmFrameRate, or -DeterministicAudio) is stepped by the capture: each tick renders exactly the capture clock's
  // advance, so sound and frames share one timeline however slowly the editor runs.
  double AudioClock = 0.0;
  int32 PrevRenderEveryTick = 1;
  FString AudioPath, AudioError;
  double AudioSeconds = 0.0, AudioPeakDb = 0.0;
  // While the editor silences itself (RecordSilencedForMcp): the two console variables as they were; bSoundLost where the
  // engine lacks one of them and the sound of that time is gone.
  enum class ESilenced : uint8 { No, Yes, Ending } Silenced = ESilenced::No;
  bool bSoundLost = false;
  int32 PrevMute = 0, PrevNoAppVolume = 0;
  // After stop: the last frames still being written on workers (until WritesDeadline), then the encode.
  bool bWriting = false;
  double WritesDeadline = 0.0;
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
/** The window the play view is in; null once it is gone. */
TSharedPtr<SWindow> PlayWindowForMcp(const FMcpVideoCapture &C);
/** Stop the grabber; with bFlush, draw the play window until the frames already asked for are read. */
void ShutdownGrabberForMcp(FMcpVideoCapture &C, bool bFlush);
/** Frame list with each frame shown until the next one was drawn, so the video plays at the game's real pace. */
bool WriteConcatListForMcp(FMcpVideoCapture &C, int32 &OutFrames, double &OutSeconds);
/** Start taking the main submix's sound of the play world's audio device; false (with OutError) if it has none. */
bool StartAudioForMcp(FMcpVideoCapture &C, UWorld *PlayWorld, double Now, FString &OutError);
/** The editor turns every sound down to nothing while its window is not in front, and does it before the main submix, so
 *  the sound track came out silent. While bSilenced the mixer leaves that volume out and the finished output is muted
 *  instead, past the recording: it has its sound, and nobody hears a game from the background. Called every tick; false
 *  puts the volume back, and the output a call later, once the mixer has taken it. */
void RecordSilencedForMcp(FMcpVideoCapture &C, bool bSilenced);
/** Render the sound up to Now on the capture clock (non-realtime devices only), and follow the editor's window as it comes
 *  to the front or leaves it. */
void TickAudioForMcp(FMcpVideoCapture &C, double Now);
/** Stop the sound recording and write it next to the video as <name>.wav. */
void FinishAudioForMcp(FMcpVideoCapture &C);
void StartEncodeForMcp(FMcpVideoCapture &C);
void PollEncodeForMcp(FMcpVideoCapture &C);
/** Why a capture that ended has no picture at all. */
FString NoPictureForMcp(const FMcpVideoCapture &C);
/** Seconds on the capture's clock: wall time, or the play world's real-time clock, which a fixed step advances and which goes
 *  on when the game changes level (each world counts from zero). */
double ClockForMcp(FMcpVideoCapture &C);
/** What video_capture_status answers: the state, the frames, the audio and the encode. */
TSharedPtr<FJsonObject> StatusForMcp(FMcpVideoCapture &C);

}  // namespace McpVideoCapture
