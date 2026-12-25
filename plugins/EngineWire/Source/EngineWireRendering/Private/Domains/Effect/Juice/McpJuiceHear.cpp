// Copyright (c) 2025 EngineWire Contributors
// measure_juice's ear (McpJuiceLive.h): the main submix's output tapped as a mono mix, and the level and pitch of a
// stretch of it. Pitch is YIN (de Cheveigne and Kawahara 2002): the difference function d(tau), normalized by its
// cumulative mean, its first dip under 0.15 taken (the absolute threshold step), refined by parabolic interpolation.
#include "Domains/Effect/Juice/McpJuiceLive.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "AudioThread.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#if __has_include("ISubmixBufferListener.h")
#include "ISubmixBufferListener.h" // AudioDevice.h held ISubmixBufferListener before
#endif
#include "Misc/App.h"
#include "Misc/ScopeLock.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Sound/SoundSubmix.h"

namespace McpJuiceLive {
class FEar final : public ISubmixBufferListener {
public:
  mutable FCriticalSection Lock;
  TArray<float> Mono;
  int32 Rate = 48000;
  float WasUnfocusedVolume = 0.0f;
  uint32 WasActiveDevice = INDEX_NONE;
  bool bWasSolo = false; // Play already solos its first client's device
  bool bSoloSet = false; // the ear soloed the game's device, taken off again when it closes
  Audio::FMixerPlatformNonRealtime *Offline = nullptr; // the device renders on demand, not to a sound card
  int32 WasRenderEveryTick = 1;
  static constexpr int32 MaxSamples = 48000 * 120;  // two minutes at 48 kHz

  virtual void OnNewSubmixBuffer(const USoundSubmix *OwningSubmix, float *AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate,
                                 double AudioClock) override {
    (void)OwningSubmix;
    (void)AudioClock;
    if (NumChannels <= 0 || !AudioData) {
      return;
    }
    FScopeLock Guard(&Lock);
    Rate = SampleRate;
    const int32 Frames = NumSamples / NumChannels;
    for (int32 Frame = 0; Frame < Frames && Mono.Num() < MaxSamples; ++Frame) {
      float Sum = 0.0f;
      for (int32 Channel = 0; Channel < NumChannels; ++Channel) {
        Sum += AudioData[Frame * NumChannels + Channel];
      }
      Mono.Add(Sum / NumChannels);
    }
  }
#if MCP_HAS_SUBMIX_LISTENER_RENDERING_QUERY
  // Rendering even in silence keeps the stream continuous, so a sample's index is its time (a submix that cannot
  // disable itself in silence, before this query, always renders).
  virtual bool IsRenderingAudio() const override { return true; }
#endif
};

TSharedRef<FEar, ESPMode::ThreadSafe> OpenEar(UWorld &World, bool &bOutListening) {
  TSharedRef<FEar, ESPMode::ThreadSafe> Ear = MakeShared<FEar, ESPMode::ThreadSafe>();
  FAudioDevice *Device = World.GetAudioDeviceRaw();
  bOutListening = Device != nullptr;
  // The player hears the game with its window in front. Behind other windows the app mixes at the unfocused
  // multiplier (0 by default), and the editor mutes every audio device but the active one, which follows whichever
  // viewport takes focus (a game viewport's world, or the level editor's), so it can move while the ear listens. The
  // ear mixes as a focused window would and solos the game's device, as Play's "solo audio in the first client"
  // setting does (a solo device stays the only one heard whatever takes focus); both are put back when it closes.
  Ear->WasUnfocusedVolume = FApp::GetUnfocusedVolumeMultiplier();
  FApp::SetUnfocusedVolumeMultiplier(1.0f);
  if (FAudioDeviceManager *Manager = Device && GEngine ? GEngine->GetAudioDeviceManager() : nullptr) {
    const FAudioDeviceHandle Active = Manager->GetActiveAudioDevice();
    Ear->WasActiveDevice = Active.IsValid() ? Active.GetDeviceID() : INDEX_NONE;
    Ear->bWasSolo = GetDefault<ULevelEditorPlaySettings>()->SoloAudioInFirstPIEClient;
    Manager->SetSoloDevice(Device->DeviceID);
    Ear->bSoloSet = true;
    // The solo unmutes the game's device on the audio thread: a device the editor muted while it had no solo (another
    // viewport took focus since the last measure) would play the first call muted, then ramp in. The unmute lands first.
    FAudioCommandFence Unmuted;
    Unmuted.BeginFence();
    Unmuted.Wait();
  }
  // A device with no sound card (the non-realtime renderer, -DeterministicAudio) mixes a fixed stretch each update, set
  // when the device was made from that frame's delta: in a slow editor, seconds of audio a frame against the game's
  // 1/fps. The ear renders it as Movie Render Queue does, the frame's own delta each frame, so a sample is game time.
  if (Device && Device->IsNonRealtime()) {
    // Every audio device is a mixer device since 5.0.
    Audio::IAudioMixerPlatformInterface *Platform = static_cast<Audio::FMixerDevice *>(Device)->GetAudioMixerPlatform();
    IConsoleVariable *EveryTick = IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick"));
    if (Platform && Platform->IsNonRealtime() && EveryTick) {
      Ear->Offline = static_cast<Audio::FMixerPlatformNonRealtime *>(Platform);
      Ear->WasRenderEveryTick = EveryTick->GetInt();
      EveryTick->Set(0, ECVF_SetByCode);
    }
  }
  if (Device) {
#if MCP_HAS_SUBMIX_LISTENER_SHARED_REF
    Device->RegisterSubmixBufferListener(StaticCastSharedRef<ISubmixBufferListener>(Ear), Device->GetMainSubmixObject());
#else
    Device->RegisterSubmixBufferListener(&Ear.Get(), nullptr);
#endif
  }
  return Ear;
}

void Listen(FEar &Ear, double Seconds) {
  if (Ear.Offline && Seconds > 0) {
    Ear.Offline->RenderAudio(Seconds);
  }
}

void CloseEar(UWorld &World, const TSharedRef<FEar, ESPMode::ThreadSafe> &Ear) {
  if (IConsoleVariable *EveryTick = Ear->Offline ? IConsoleManager::Get().FindConsoleVariable(TEXT("au.nrt.RenderEveryTick")) : nullptr) {
    EveryTick->Set(Ear->WasRenderEveryTick, ECVF_SetByCode);
  }
  FApp::SetUnfocusedVolumeMultiplier(Ear->WasUnfocusedVolume);
  if (FAudioDeviceManager *Manager = GEngine ? GEngine->GetAudioDeviceManager() : nullptr) {
    // The solo is taken off whether or not an active device was known to go back to.
    if (Ear->bSoloSet && !Ear->bWasSolo) {
      Manager->SetSoloDevice(INDEX_NONE);
    }
    if (Ear->WasActiveDevice != INDEX_NONE) {
      Manager->SetActiveDevice(Ear->WasActiveDevice);
    }
  }
  if (FAudioDevice *Device = World.GetAudioDeviceRaw()) {
#if MCP_HAS_SUBMIX_LISTENER_SHARED_REF
    Device->UnregisterSubmixBufferListener(StaticCastSharedRef<ISubmixBufferListener>(Ear), Device->GetMainSubmixObject());
#else
    Device->UnregisterSubmixBufferListener(&Ear.Get(), nullptr);
#endif
    // The audio thread may be inside OnNewSubmixBuffer: let it finish before the ear can go.
    Device->FlushAudioRenderingCommands();
  }
}

int64 Heard(const FEar &Ear, int32 &OutRate) {
  FScopeLock Guard(&Ear.Lock);
  OutRate = Ear.Rate;
  return Ear.Mono.Num();
}

TArray<float> Copy(const FEar &Ear, int64 From, int32 Num) {
  FScopeLock Guard(&Ear.Lock);
  const int64 Start = FMath::Clamp<int64>(From, 0, Ear.Mono.Num());
  const int64 End = FMath::Clamp<int64>(From + Num, Start, Ear.Mono.Num());
  return TArray<float>(Ear.Mono.GetData() + Start, static_cast<int32>(End - Start));
}

double LevelDb(const TArray<float> &Samples) {
  double Sum = 0.0;
  for (const float Sample : Samples) {
    Sum += double(Sample) * Sample;
  }
  const double Rms = Samples.Num() > 0 ? FMath::Sqrt(Sum / Samples.Num()) : 0.0;
  return Rms > 1e-10 ? 20.0 * FMath::LogX(10.0, Rms) : -200.0;
}

int32 Onset(const TArray<float> &Samples, float Threshold) {
  for (int32 Index = 0; Index < Samples.Num(); ++Index) {
    if (FMath::Abs(Samples[Index]) > Threshold) {
      return Index;
    }
  }
  return INDEX_NONE;
}

double Pitch(const TArray<float> &Samples, int32 Rate, double MinHz, double MaxHz) {
  const int32 MinTau = FMath::Max(2, FMath::FloorToInt(Rate / MaxHz)), MaxTau = FMath::CeilToInt(Rate / FMath::Max(MinHz, 1.0));
  const int32 Window = Samples.Num() - MaxTau - 1;
  if (Window < MaxTau || MaxTau <= MinTau) {
    return 0.0;
  }
  // d(tau) = sum (x[j] - x[j + tau])^2 over the window; d'(tau) = d(tau) tau / sum of d up to tau.
  TArray<double> Normalized;
  Normalized.Init(1.0, MaxTau + 2);
  double Running = 0.0;
  for (int32 Tau = 1; Tau <= MaxTau + 1; ++Tau) {
    double Difference = 0.0;
    for (int32 J = 0; J < Window; ++J) {
      const double Delta = double(Samples[J]) - Samples[J + Tau];
      Difference += Delta * Delta;
    }
    Running += Difference;
    Normalized[Tau] = Running > 0.0 ? Difference * Tau / Running : 1.0;
  }
  int32 Best = INDEX_NONE;
  for (int32 Tau = MinTau; Tau <= MaxTau && Best == INDEX_NONE; ++Tau) {
    if (Normalized[Tau] < 0.15) {
      // The dip's own minimum, past the first sample under the threshold.
      while (Tau + 1 <= MaxTau && Normalized[Tau + 1] < Normalized[Tau]) {
        ++Tau;
      }
      Best = Tau;
    }
  }
  if (Best == INDEX_NONE) {
    return 0.0;
  }
  const double A = Normalized[Best - 1], B = Normalized[Best], C = Normalized[Best + 1];
  const double Shift = (A - 2.0 * B + C) != 0.0 ? 0.5 * (A - C) / (A - 2.0 * B + C) : 0.0;
  return Rate / (Best + FMath::Clamp(Shift, -1.0, 1.0));
}
} // namespace McpJuiceLive
