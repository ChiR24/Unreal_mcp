// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Convolution/McpConvolutionRoute.h"

#include "EffectConvolutionReverb.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Sound/AudioVolume.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"

namespace McpConvolutionRoute
{
namespace
{
// The send's level as the mixer sets it (FMixerSource::SetSubmixSendInfo) for a sound Distance away.
float SendGain(const FSoundSubmixSendInfo& Send, float Distance)
{
    if (Send.SendLevelControlMethod == ESendLevelControlMethod::Manual)
    {
        return Send.DisableManualSendClamp ? Send.SendLevel : FMath::Clamp(Send.SendLevel, 0.0f, 1.0f);
    }
    const float Alpha = FMath::Clamp((Distance - Send.MinSendDistance) / FMath::Max(Send.MaxSendDistance - Send.MinSendDistance, 1.0f), 0.0f, 1.0f);
    const float Level = Send.SendLevelControlMethod == ESendLevelControlMethod::Linear ? FMath::Lerp(Send.MinSendLevel, Send.MaxSendLevel, Alpha)
                                                                                        : Send.CustomSendLevelCurve.GetRichCurveConst()->Eval(Alpha);
    return FMath::Clamp(Level, 0.0f, 1.0f);
}
} // namespace

FRoute RouteOf(const AAudioVolume& Volume)
{
    FRoute Out;
    int32 Audible = 0, Presets = 0, Effects = 0;
    for (const FAudioVolumeSubmixSendSettings& Sends : Volume.GetSubmixSendSettings())
    {
        if (Sends.ListenerLocationState != EAudioVolumeLocationState::InsideTheVolume)
        {
            continue;
        }
        for (const FSoundSubmixSendInfo& Send : Sends.SubmixSends)
        {
            const float Gain = SendGain(Send, 100.0f);
            if (Gain <= 0.0f || !Send.SoundSubmix)
            {
                continue; // a muted send reaches no reverb
            }
            ++Audible;
            const USoundSubmix* Submix = Cast<USoundSubmix>(Send.SoundSubmix);
            for (int32 I = 0; Submix && I < Submix->SubmixEffectChain.Num(); ++I)
            {
                const USubmixEffectConvolutionReverbPreset* Preset = Cast<USubmixEffectConvolutionReverbPreset>(Submix->SubmixEffectChain[I]);
                Presets += Preset ? 1 : 0;
                if (Preset && !Out.Preset)
                {
                    Out = {Submix, Preset, Gain, FString()};
                    Effects = Submix->SubmixEffectChain.Num();
                }
            }
        }
    }
    if (!Out.Preset)
    {
        return Out;
    }
    TArray<FString> Why;
    if (Audible > 1)
    {
        Why.Add(FString::Printf(TEXT("it sends to %d submixes"), Audible));
    }
    if (Effects > 1 || Presets > 1)
    {
        Why.Add(FString::Printf(TEXT("its submixes run %d effects"), FMath::Max(Effects, Presets)));
    }
    const FReverbSettings& Plate = Volume.GetReverbSettings();
    if (Plate.bApplyReverb && Plate.ReverbEffect)
    {
        Why.Add(TEXT("it applies a plate reverb too"));
    }
    Out.Unsupported = FString::Join(Why, TEXT(", "));
    return Out;
}

bool SameRoute(const AAudioVolume& A, const AAudioVolume& B)
{
    const FRoute RouteA = RouteOf(A), RouteB = RouteOf(B);
    const FInteriorSettings &InteriorA = A.GetInteriorSettings(), &InteriorB = B.GetInteriorSettings();
    return RouteA.Submix == RouteB.Submix && RouteA.Preset == RouteB.Preset && FMath::IsNearlyEqual(RouteA.Gain, RouteB.Gain) &&
           RouteA.Unsupported == RouteB.Unsupported && FMath::IsNearlyEqual(InteriorA.ExteriorVolume, InteriorB.ExteriorVolume) &&
           FMath::IsNearlyEqual(InteriorA.ExteriorLPF, InteriorB.ExteriorLPF);
}

bool Restricted(const FRoute& Route)
{
    const UObject* Reached[] = {Route.Submix, Route.Preset, Route.Preset ? Route.Preset->ImpulseResponse.Get() : nullptr};
    for (const UObject* Asset : Reached)
    {
        if (Asset && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Asset))
        {
            return true;
        }
    }
    return false;
}

FString PastBudget(const FRoute& Route)
{
    const UAudioImpulseResponse* Ir = Route.Preset ? Route.Preset->ImpulseResponse.Get() : nullptr;
    const int32 Channels = Ir ? FMath::Max(1, Ir->NumChannels) : 1;
    const int64 Frames = Ir ? int64(Ir->ImpulseResponse.Num()) / Channels : 0;
    // mcp-cap: bound impulseResponse (an audit plays at most 8 s at 48 kHz; a longer response is unchecked, never cut)
    if (Frames <= MaxPlayFrames)
    {
        return FString();
    }
    return FString::Printf(TEXT("its impulse response holds %lld frames (%.1f s), past the %d an audit plays"), static_cast<int64>(Frames),
                           Ir->SampleRate > 0 ? double(Frames) / Ir->SampleRate : 0.0, MaxPlayFrames);
}
} // namespace McpConvolutionRoute
