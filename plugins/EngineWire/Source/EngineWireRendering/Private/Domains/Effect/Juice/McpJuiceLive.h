// Copyright (c) 2025 EngineWire Contributors
// manage_effect measure_juice: a juice bundle measured in the running game, as the player sees and hears it. The class
// is spawned before the first player's camera and each event is called at each magnitude in turn, a quiet gap between.
// Every frame the camera's view is read (how far the shake turns and moves it from where it rested before the call)
// and the world's time dilation (how long the hit pause holds, in seconds of the run's fixed-step clock); the main submix's output is tapped
// (ISubmixBufferListener) for the level of each call's sound and its pitch, found by YIN (de Cheveigne and Kawahara
// 2002: the cumulative mean normalized difference function, its first dip under a threshold, refined by a parabola).
// The measures are judged against the model each call's receipt was held to: the shake grows as its scale
// (trauma squared), settles back to rest, the pause lasts its seconds, and the sound plays at the volume and pitch the
// receipt commanded (level differences as 20 log10 of the volume ratio, pitch over the commanded pitch constant).
#pragma once

#include "CoreMinimal.h"
#include "Domains/Effect/Juice/McpJuice.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpJuiceLive {
// The mono mix of the main submix since the ear was opened, appended on the audio render thread.
class FEar;
TSharedRef<FEar, ESPMode::ThreadSafe> OpenEar(UWorld &World, bool &bOutListening);
void CloseEar(UWorld &World, const TSharedRef<FEar, ESPMode::ThreadSafe> &Ear);
// One frame of Seconds heard: a device that renders on demand renders that much; one on a sound card runs by itself.
void Listen(FEar &Ear, double Seconds);
// Samples heard so far and the rate; Copy takes [From, From + Num) (fewer when not yet heard).
int64 Heard(const FEar &Ear, int32 &OutRate);
TArray<float> Copy(const FEar &Ear, int64 From, int32 Num);

// Analysis on mono samples (McpJuiceHear.cpp): level in dB full scale, and the fundamental by YIN, 0 when unvoiced.
double LevelDb(const TArray<float> &Samples);
double Pitch(const TArray<float> &Samples, int32 Rate, double MinHz, double MaxHz);
// The first sample at or after From louder than Threshold, INDEX_NONE when none.
int32 Onset(const TArray<float> &Samples, float Threshold);

// One call measured.
struct FCall {
  int32 Event = 0;
  double Magnitude = 0;
  McpJuice::FOut Model;
  double CommandedVolume = 0, CommandedPitch = 1, CommandedShake = 0, CommandedHitstop = 0;  // the receipt
  double ShakePeakDeg = 0, ShakeRmsDeg = 0, ShakeEndDeg = 0, ShakePeakCm = 0, SettledAt = -1;  // seconds after the call
  double PausedFor = 0;  // undilated seconds the world's dilation stayed below 1
  double FrameSeconds = 0;  // the watch's mean frame time
  double LevelDb = -200, PitchHz = 0, PeakDb = -200;  // PeakDb: the loudest sample of the watch
  int32 Samples = 0;  // mixed samples the ear took during the watch
  bool bHeard = false;
  bool bCalled = false;  // the probe had the event's function and it ran
  int64 HeardFrom = 0;
};

bool Handle(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// The calls judged (McpJuiceLiveJudge.cpp): rules called, shake, settle, pause, loudness, pitch, heard.
TSharedPtr<FJsonObject> Judge(const McpJuice::FSpec &Spec, const TArray<FCall> &Calls, bool bListening);
} // namespace McpJuiceLive
