#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Containers/Ticker.h"
#include "Sound/SoundWave.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"

// play_sound playback measure: plays a sound and reads the level the mixer's own per-sound meter (its envelope
// follower) reports while it plays, so a caller that cannot hear tells a working sound from a silent one.
// au.DumpActiveSounds only proves a sound started (a 0.2 s click is over before it lists anything), and a
// MetaSound whose audio output is never fed starts, lists and finishes like any other.
// Time is the audio device's own clock (the audio it has rendered), not the wall clock: under the non-realtime
// renderer (-DeterministicAudio) the device renders one frame's worth of audio per editor frame, so on a slow editor
// a 0.2 s click takes many wall seconds to play out, and a wall-clock window would cut every sound short.
namespace
{
constexpr double McpSoundSilentDb = -60.0;
constexpr int32 McpSoundMeasureSteps = 100;
// The wall-clock bound on a measure whose audio clock stops advancing (a stalled or suspended device).
constexpr double McpSoundMeasureWallSeconds = 120.0;

struct FMcpSoundMeasure
{
  TWeakObjectPtr<UAudioComponent> Component;
  TWeakObjectPtr<const USoundWave> Wave;
  FAudioDeviceHandle Device;
  double StartAudio = 0.0, StartReal = 0.0, MaxSeconds = 5.0, Step = 0.05, Peak = 0.0, Sum = 0.0;
  double LastAudio = 0.0, LongestGap = 0.0; // the most audio rendered between two editor frames
  int32 Updates = 0;
  TArray<double> Timeline; // the loudest reading in each step, -1 for a step no reading landed in
  bool bFinished = false;
  FMcpEditorRunHold Hold;
};

// The meter is read once per editor frame, whatever the level, so one frame that took most of the run left the sound
// unheard: an editor that stood still for 5 s was answered with SILENT for a MetaSound that plays.
constexpr bool McpSoundUnheard(double LongestGap, double AudioSeconds)
{
  return LongestGap > 0.5 && LongestGap > 0.5 * AudioSeconds;
}
static_assert(McpSoundUnheard(4.9, 4.95) && !McpSoundUnheard(0.3, 5.0) && !McpSoundUnheard(0.06, 0.06),
              "a standstill is told; slow frames and a short click are not one");

double McpSoundLevelDb(double Linear)
{
  return Linear > 1e-6 ? FMath::RoundToDouble(200.0 * FMath::LogX(10.0, Linear)) / 10.0 : -120.0;
}

double McpSoundMeasureElapsed(const FMcpSoundMeasure &Run)
{
  return Run.Device.IsValid() ? Run.Device->GetAudioClock() - Run.StartAudio : 0.0;
}

void McpSoundMeasureReading(FMcpSoundMeasure &Run, float Value)
{
  const double Elapsed = McpSoundMeasureElapsed(Run);
  const int32 Index = FMath::Clamp(static_cast<int32>(Elapsed / Run.Step), 0, McpSoundMeasureSteps - 1);
  while (Run.Timeline.Num() <= Index)
  {
    Run.Timeline.Add(-1.0);
  }
  Run.Timeline[Index] = FMath::Max(Run.Timeline[Index], static_cast<double>(Value));
  Run.Peak = FMath::Max(Run.Peak, static_cast<double>(Value));
  Run.Sum += Value;
  ++Run.Updates;
}

TSharedPtr<FJsonObject> McpSoundMeasureResult(const FMcpSoundMeasure &Run, const FString &Ended, double AudioSeconds,
                                              double WallSeconds)
{
  TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
  Data->SetNumberField(TEXT("audioSeconds"), FMath::RoundToDouble(100.0 * AudioSeconds) / 100.0);
  Data->SetNumberField(TEXT("wallSeconds"), FMath::RoundToDouble(100.0 * WallSeconds) / 100.0);
  Data->SetBoolField(TEXT("nonRealtimeAudio"), Run.Device.IsValid() && Run.Device->IsNonRealtime());
  Data->SetNumberField(TEXT("peakDb"), McpSoundLevelDb(Run.Peak));
  Data->SetNumberField(TEXT("averageDb"), McpSoundLevelDb(Run.Updates > 0 ? Run.Sum / Run.Updates : 0.0));
  Data->SetBoolField(TEXT("silent"), McpSoundLevelDb(Run.Peak) < McpSoundSilentDb);
  Data->SetNumberField(TEXT("envelopeUpdates"), Run.Updates);
  Data->SetStringField(TEXT("endedBecause"), Ended);
  Data->SetNumberField(TEXT("timelineStepSeconds"), Run.Step);
  TArray<TSharedPtr<FJsonValue>> Timeline;
  for (const double Reading : Run.Timeline)
  {
    if (Reading < 0.0)
    {
      Timeline.Add(MakeShared<FJsonValueNull>());
    }
    else
    {
      Timeline.Add(MakeShared<FJsonValueNumber>(McpSoundLevelDb(Reading)));
    }
  }
  Data->SetArrayField(TEXT("timeline"), Timeline);
  McpHandlerUtils::MarkNoAssetsChanged(Data); // the sound asset is played, not changed
  return Data;
}

// The meter is read once per editor frame, so at a few frames a second it misses a short hit's peak and reads its
// tail: two recordings could not be level-matched. A Sound Wave's own samples answer that exactly (16-bit PCM). A
// procedural one (a MetaSound) has none, and the engine logs a warning when asked.
void McpAddWaveLevels(const USoundWave *Wave, const TSharedPtr<FJsonObject> &Data)
{
  TArray<uint8> Pcm;
  uint32 SampleRate = 0;
  uint16 Channels = 0;
  if (!Wave || Wave->bProcedural || !Wave->GetImportedSoundWaveData(Pcm, SampleRate, Channels) || SampleRate == 0 || Channels == 0)
  {
    return;
  }
  const int16 *Samples = reinterpret_cast<const int16 *>(Pcm.GetData());
  const int32 Count = Pcm.Num() / static_cast<int32>(sizeof(int16));
  double Peak = 0.0, SumSquares = 0.0;
  for (int32 Index = 0; Index < Count; ++Index)
  {
    const double Value = FMath::Abs(static_cast<double>(Samples[Index])) / 32768.0;
    Peak = FMath::Max(Peak, Value);
    SumSquares += Value * Value;
  }
  Data->SetNumberField(TEXT("wavePeakDb"), McpSoundLevelDb(Peak));
  Data->SetNumberField(TEXT("waveRmsDb"), McpSoundLevelDb(Count > 0 ? FMath::Sqrt(SumSquares / Count) : 0.0));
  Data->SetNumberField(TEXT("waveSeconds"), FMath::RoundToDouble(100.0 * Count / Channels / SampleRate) / 100.0);
}

FString McpStalledSoundWarning(double AudioSeconds)
{
  return FString::Printf(TEXT("In %.0f s of wall time the audio device rendered only %.2f s of audio, short of "
                              "maxSeconds: the device is stalled or suspended, or its non-realtime renderer renders one "
                              "frame of audio per editor frame and the editor runs too slowly."),
                         McpSoundMeasureWallSeconds, AudioSeconds);
}

FString McpSilentSoundWarning(const FMcpSoundMeasure &Run, bool bDeviceMuted)
{
  if (bDeviceMuted)
  {
    return TEXT("The world's audio device is muted (another world's device is the active one), so every sound reads "
                "silent here.");
  }
  return Run.Updates == 0
             ? TEXT("The engine never rendered it: it has nothing to play (a Sound Cue with no wave reaching its "
                    "output), or it failed to start or was culled (a concurrency limit, no free voice).")
             : TEXT("It played but stayed below -60 dB: nothing feeds its output (an empty Sound Cue, a MetaSound "
                    "whose audio output is unconnected) or a gain or volume of 0 silences it.");
}
} // namespace

namespace McpAudioHandlers
{
bool HandleMeasureActions(UEngineWireSubsystem *Self, const FString &RequestId, const FString &Lower,
                          const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
  if (Lower != TEXT("play_sound_measure"))
  {
    return false;
  }
  FString SoundPath;
  Payload->TryGetStringField(TEXT("soundPath"), SoundPath);
  USoundBase *Sound = SoundPath.IsEmpty() ? nullptr : ResolveSoundAsset(SoundPath);
  if (!Sound)
  {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              FString::Printf(TEXT("Sound asset not found: %s"), *SoundPath), TEXT("ASSET_NOT_FOUND"));
    return true;
  }
  // A running game's world while PIE plays: its audio device is the active one and the editor world's is muted.
  UWorld *World = McpAudibleWorld();
  FAudioDeviceHandle Device = World ? World->GetAudioDevice() : FAudioDeviceHandle();
  double Volume = 1.0, MaxSeconds = 5.0;
  Payload->TryGetNumberField(TEXT("volume"), Volume);
  Payload->TryGetNumberField(TEXT("maxSeconds"), MaxSeconds);
  UAudioComponent *Comp = Device.IsValid()
                              ? UGameplayStatics::CreateSound2D(World, Sound, static_cast<float>(Volume), 1.f, 0.f,
                                                                nullptr, false, true)
                              : nullptr;
  if (!Comp)
  {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("No sound could be created: the editor has no audio device (-nosound) or the "
                                   "sound is not playable."),
                              TEXT("AUDIO_UNAVAILABLE"));
    return true;
  }

  TSharedRef<FMcpSoundMeasure> Run = MakeShared<FMcpSoundMeasure>();
  Run->Component = Comp;
  Run->Wave = Cast<USoundWave>(Sound);
  Run->Device = Device;
  Run->MaxSeconds = FMath::Clamp(MaxSeconds, 0.2, 20.0);
  // Looping sounds and every MetaSound report about 10000 s, so only maxSeconds bounds them.
  const double Duration = Sound->GetDuration();
  const double Window = Duration < 9000.0 ? FMath::Min(Run->MaxSeconds, Duration + 0.3) : Run->MaxSeconds;
  Run->Step = FMath::Max(0.05, Window / McpSoundMeasureSteps);
  const bool bDeviceMuted = Device->IsAudioDeviceMuted();
  // Off the editor's master volume, which drops to the unfocused level (0 by default) whenever the editor is in
  // the background: the meter reads a sound after its volume, so every sound would read silent.
  Comp->bIsPreviewSound = true;
  // And as a UI sound, as the editor's own preview is: outside Play the audio device runs a paused update, which holds
  // every other sound's wave instances still, so a one-shot stopped part way through and never reported finished.
  Comp->bIsUISound = true;
  // Bound before Play: the active sound turns its envelope follower on only when one of these is bound then.
  Comp->OnAudioSingleEnvelopeValueNative.AddLambda(
      [Run](const UAudioComponent *, const USoundWave *, const float Value) { McpSoundMeasureReading(*Run, Value); });
  Comp->OnAudioFinishedNative.AddLambda([Run](UAudioComponent *) { Run->bFinished = true; });
  // The meter is read once per editor frame, and a minimized, throttled editor draws about 3 a second: a short
  // click would fall between two readings. A screenshot's restore (no focus taken) and the throttle off, undone below.
  Run->Hold = BeginEditorRunForMcp();
  Run->StartReal = FPlatformTime::Seconds();
  Run->StartAudio = Device->GetAudioClock();
  Comp->Play();

  TWeakObjectPtr<UEngineWireSubsystem> WeakSelf(Self);
  FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda([WeakSelf, Run, RequestId, RequestingSocket, SoundPath, bDeviceMuted](float) -> bool {
        UAudioComponent *Playing = Run->Component.Get();
        const double Elapsed = McpSoundMeasureElapsed(*Run);
        const double Wall = FPlatformTime::Seconds() - Run->StartReal;
        Run->LongestGap = FMath::Max(Run->LongestGap, Elapsed - Run->LastAudio);
        Run->LastAudio = Elapsed;
        const bool bStalled = Wall >= McpSoundMeasureWallSeconds;
        if (!Run->bFinished && Playing && Elapsed < Run->MaxSeconds && !bStalled)
        {
          return true;
        }
        // finished on its own, cut at maxSeconds of audio, gone (stopped, or its PIE world ended), or the device
        // rendered too little audio to reach maxSeconds within the wall-clock bound.
        const FString Ended = Run->bFinished               ? TEXT("finished")
                              : !Playing                   ? TEXT("stopped")
                              : Elapsed >= Run->MaxSeconds ? TEXT("maxSeconds")
                                                           : TEXT("audioStalled");
        if (Playing && !Run->bFinished)
        {
          Playing->Stop();
        }
        EndEditorRunForMcp(Run->Hold);
        UEngineWireSubsystem *Owner = WeakSelf.Get();
        if (!Owner)
        {
          return false;
        }
        const TSharedPtr<FJsonObject> Data = McpSoundMeasureResult(*Run, Ended, Elapsed, Wall);
        McpAddWaveLevels(Run->Wave.Get(), Data);
        const bool bSilent = Data->GetBoolField(TEXT("silent"));
        const bool bUnheard = McpSoundUnheard(Run->LongestGap, Elapsed);
        const FString StoodStill = FString::Printf(TEXT("The editor stood still for %.1f s of the %.1f s the sound played"), Run->LongestGap, Elapsed);
        if (bSilent && bUnheard && !bDeviceMuted)
        {
          const FString Unheard = FString::Printf(TEXT("%s and read its meter %d time(s), so nothing was measured: this says nothing about %s. Send the call again."), *StoodStill, Run->Updates, *SoundPath);
          Owner->RunLatentReply(RequestId, TEXT("manage_audio play_sound_measure"), [Owner, RequestingSocket, RequestId, Unheard]() {
            Owner->SendAutomationError(RequestingSocket, RequestId, Unheard, TEXT("NOT_MEASURED"));
          });
          return false;
        }
        const FString Message =
            FString::Printf(TEXT("%s%s: peak %.1f dB, average %.1f dB over %.2f s (%s)"), bSilent ? TEXT("SILENT ") : TEXT(""),
                            *SoundPath, Data->GetNumberField(TEXT("peakDb")), Data->GetNumberField(TEXT("averageDb")),
                            Elapsed, *Ended);
        TArray<FString> Warnings;
        if (Ended == TEXT("audioStalled"))
        {
          Warnings.Add(McpStalledSoundWarning(Elapsed));
        }
        else if (bSilent)
        {
          Warnings.Add(McpSilentSoundWarning(*Run, bDeviceMuted));
        }
        else if (bUnheard)
        {
          Warnings.Add(StoodStill + TEXT(", so a louder moment may have been missed: measure again before you match levels by it."));
        }
        // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
        // change watch, undo block, journal), which a reply sent straight from here would skip.
        Owner->RunLatentReply(RequestId, TEXT("manage_audio play_sound_measure"), [Owner, RequestingSocket, RequestId, Message, Data, Warnings]() {
          SendStandardSuccessResponse(Owner, RequestingSocket, RequestId, Message, Data, Warnings);
        });
        return false;
      }),
      0.0f);
  return true;
}
} // namespace McpAudioHandlers
