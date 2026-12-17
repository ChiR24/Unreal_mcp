// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionWrite.h"

#include "Domains/Audio/Convolution/McpConvolutionPlay.h"
#include "Domains/Audio/Convolution/McpConvolutionRoute.h"

#include "EffectConvolutionReverb.h"
#include "Sound/AudioVolume.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace McpConvolutionWrite
{
namespace
{
void Fill(UAudioImpulseResponse& Ir, const McpConvolutionSynth::FImpulse& Impulse, double Gain)
{
    Ir.NumChannels = 2;
    Ir.SampleRate = int32(Impulse.SampleRate);
    Ir.bTrueStereo = true;
    Ir.NormalizationVolumeDb = 0.0f;
    Ir.ImpulseResponse.SetNumUninitialized(2 * Impulse.Left.Num());
    for (int32 I = 0; I < Impulse.Left.Num(); ++I)
    {
        Ir.ImpulseResponse[2 * I] = float(Gain * Impulse.Left[I]);
        Ir.ImpulseResponse[2 * I + 1] = float(Gain * Impulse.Right[I]);
    }
}

// The preset's settings and impulse response as the bake plays them, written into its fields only: no effect playing
// it hears them until Apply.
void SetUp(USubmixEffectConvolutionReverbPreset& Preset, UAudioImpulseResponse& Ir)
{
    FSubmixEffectConvolutionReverbSettings& Settings = Preset.Settings;
    Settings.NormalizationVolumeDb = 0.0f;
    Settings.WetVolumeDb = 0.0f;
    Settings.DryVolumeDb = -96.0f; // the submix hears only its sends: no second copy of the dry sound
    Settings.bMixInputChannelFormatToImpulseResponseFormat = true;
    Settings.bMixReverbOutputToOutputChannelFormat = true;
    Preset.ImpulseResponse = &Ir;
}
} // namespace

bool Level(const McpConvolutionSynth::FImpulse& Impulse, double WantedDb, double& OutGain, FString& OutError)
{
    const TStrongObjectPtr<UAudioImpulseResponse> Ir(NewObject<UAudioImpulseResponse>(GetTransientPackage()));
    const TStrongObjectPtr<USubmixEffectConvolutionReverbPreset> Preset(NewObject<USubmixEffectConvolutionReverbPreset>(GetTransientPackage()));
    OutGain = 1.0;
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        Fill(*Ir, Impulse, OutGain);
        SetUp(*Preset, *Ir);
        Apply(*Preset); // a transient preset: no effect but the one Play makes plays it
        TArray<float> Left, Right;
        double SampleRate = 0.0;
        if (!McpConvolutionPlay::Play(*Preset, Left, Right, SampleRate, OutError))
        {
            return false;
        }
        // The first pass's level sets the gain; the second plays it, as the room's asset will.
        if (Pass == 0)
        {
            OutGain *= FMath::Pow(10.0, (WantedDb - McpConvolutionPlay::Measure(Left, Right, SampleRate).LevelDb) / 20.0);
        }
    }
    return true;
}

void Write(const McpConvolutionSynth::FImpulse& Impulse, double Gain, UAudioImpulseResponse& Ir, USubmixEffectConvolutionReverbPreset& Preset, USoundSubmix& Submix)
{
    Fill(Ir, Impulse, Gain);
    SetUp(Preset, Ir);
    Submix.SubmixEffectChain.Reset();
    Submix.SubmixEffectChain.Add(&Preset);
    McpConvolutionRoute::ResetLevels(Submix); // played at the levels the room was levelled at
    Ir.MarkPackageDirty();
    Preset.MarkPackageDirty();
    Submix.MarkPackageDirty();
}

void Apply(USubmixEffectConvolutionReverbPreset& Preset)
{
    Preset.SetSettings(Preset.Settings);
    Preset.SetImpulseResponse(Preset.ImpulseResponse);
}

void SendTo(AAudioVolume& Volume, USoundSubmix* Submix)
{
    FReverbSettings Reverb = Volume.GetReverbSettings();
    Reverb.bApplyReverb = false; // the convolution is the room's reverb: no plate over it
    Volume.SetReverbSettings(Reverb);
    FSoundSubmixSendInfo Send;
    Send.SoundSubmix = Submix;
    Send.SendLevelControlMethod = ESendLevelControlMethod::Manual;
    Send.SendLevel = 1.0f;
#if MCP_HAS_SUBMIX_SEND_STAGE
    Send.SendStage = ESubmixSendStage::PreDistanceAttenuation; // a room's reverberant level stays as the source moves off
#endif
    FAudioVolumeSubmixSendSettings Settings;
    Settings.ListenerLocationState = EAudioVolumeLocationState::InsideTheVolume;
    Settings.SubmixSends.Add(Send);
    Volume.SetSubmixSendSettings({Settings});
}
} // namespace McpConvolutionWrite

#endif
