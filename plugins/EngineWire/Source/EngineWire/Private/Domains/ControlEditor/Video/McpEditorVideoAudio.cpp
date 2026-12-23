// Copyright (c) 2025 EngineWire Contributors

// The sound of a control_editor video capture: the main submix of the play world's audio device, recorded from the first
// frame to the stop and written as <name>.wav beside the video.

#include "Domains/ControlEditor/McpEditorVideoCapture.h"

#include "Audio.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SampleBuffer.h"
#include "Sound/SampleBufferIO.h"

namespace McpVideoCapture {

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

void RecordSilencedForMcp(FMcpVideoCapture &C, bool bSilenced) {
  using ESilenced = FMcpVideoCapture::ESilenced;
  if (C.Silenced == (bSilenced ? ESilenced::Yes : ESilenced::No)) return;
  IConsoleVariable *Mute = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MuteAudio"));
  IConsoleVariable *NoAppVolume = IConsoleManager::Get().FindConsoleVariable(TEXT("au.DisableAppVolume"));
  if (!Mute || !NoAppVolume) {
    C.bSoundLost = true;
    return;
  }
  if (bSilenced) {
    if (C.Silenced == ESilenced::No) {
      C.PrevMute = Mute->GetInt();
      C.PrevNoAppVolume = NoAppVolume->GetInt();
    }
    Mute->Set(1, ECVF_SetByConsole);
    NoAppVolume->Set(1, ECVF_SetByConsole);
    C.Silenced = ESilenced::Yes;
  } else if (C.Silenced == ESilenced::Yes) {
    NoAppVolume->Set(C.PrevNoAppVolume, ECVF_SetByConsole);
    C.Silenced = ESilenced::Ending;
  } else {
    Mute->Set(C.PrevMute, ECVF_SetByConsole);
    C.Silenced = ESilenced::No;
  }
}

void TickAudioForMcp(FMcpVideoCapture &C, double Now) {
  if (!C.bAudio) return;
  RecordSilencedForMcp(C, FApp::GetVolumeMultiplier() <= 0.0f);
  if (!C.bAudioNonRealtime) return;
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
  // A realtime device renders sound on wall time, a non-realtime one (a Play with filmFrameRate, or -DeterministicAudio) on
  // the game's own steps.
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
  RecordSilencedForMcp(C, FApp::GetVolumeMultiplier() <= 0.0f);
  return true;
}

void FinishAudioForMcp(FMcpVideoCapture &C) {
  if (!C.bAudio) return;
  C.bAudio = false;
  RecordSilencedForMcp(C, false);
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
  float Peak = 1e-6f;  // -120 dB: no sound at all
  for (const float Sample : Recorded) Peak = FMath::Max(Peak, FMath::Abs(Sample));
  C.AudioPeakDb = 20.0 * FMath::LogX(10.0, double(Peak));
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

}  // namespace McpVideoCapture
