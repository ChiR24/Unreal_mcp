// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "AudioDefines.h"
#include "Domains/Audio/McpAudioFft.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"

namespace McpSoundscape
{
namespace
{
bool ReadZone(const FString& Word, EZone& Out)
{
    static const TPair<const TCHAR*, EZone> Words[] = {{TEXT("all"), EZone::All}, {TEXT("inside"), EZone::Inside}, {TEXT("outside"), EZone::Outside}, {TEXT("near"), EZone::Near}};
    for (const auto& Each : Words)
    {
        if (Word.Equals(Each.Key, ESearchCase::IgnoreCase))
        {
            Out = Each.Value;
            return true;
        }
    }
    return false;
}

// A sound's power spectrum, Welch-averaged over Hann windows of 4096 frames (mono sum).
TSharedPtr<const TArray<double>> PowerSpectrum(USoundBase* Sound, double& OutRate)
{
    OutRate = 48000.0;
    USoundWave* Wave = Cast<USoundWave>(Sound);
#if WITH_EDITOR
    TArray<uint8> Pcm;
    uint32 Rate = 0;
    uint16 Channels = 0;
    if (!Wave || !Wave->GetImportedSoundWaveData(Pcm, Rate, Channels) || Rate == 0 || Channels == 0)
    {
        return nullptr;
    }
    constexpr int32 N = 4096;
    const int16* Samples = reinterpret_cast<const int16*>(Pcm.GetData());
    const int32 Frames = Pcm.Num() / int32(sizeof(int16)) / Channels;
    if (Frames < N)
    {
        return nullptr;
    }
    TSharedRef<TArray<double>> Out = MakeShared<TArray<double>>();
    Out->Init(0.0, N / 2 + 1);
    TArray<double> Re, Im;
    for (int32 Start = 0; Start + N <= Frames; Start += N / 2)
    {
        Re.Init(0.0, N);
        Im.Init(0.0, N);
        for (int32 I = 0; I < N; ++I)
        {
            double Sum = 0.0;
            for (int32 C = 0; C < Channels; ++C)
            {
                Sum += Samples[(Start + I) * Channels + C];
            }
            Re[I] = Sum * (0.5 - 0.5 * FMath::Cos(2.0 * PI * I / N));
        }
        McpAudioFft::Transform(Re, Im, false);
        for (int32 K = 0; K <= N / 2; ++K)
        {
            (*Out)[K] += Re[K] * Re[K] + Im[K] * Im[K];
        }
    }
    OutRate = double(Rate);
    return Out;
#else
    return nullptr;
#endif
}
} // namespace

bool ReadOptions(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError, FString& OutCode)
{
    if (!McpAcousticAnalysis::ReadOptions(Payload, Out.Region, OutError))
    {
        return false;
    }
    Out.Region.Prefix = TEXT("Soundscape");
    Payload->TryGetStringField(TEXT("prefix"), Out.Prefix);
    Out.Prefix = FPaths::MakeValidFileName(Out.Prefix, TEXT('_'));
    Payload->TryGetNumberField(TEXT("voiceBudget"), Out.VoiceBudget);
    Payload->TryGetNumberField(TEXT("listenerHeight"), Out.ListenerHeightCm);
    Payload->TryGetNumberField(TEXT("listenerSpacing"), Out.ListenerSpacingCm);
    Payload->TryGetNumberField(TEXT("candidateSpacing"), Out.CandidateSpacingCm);
    Payload->TryGetNumberField(TEXT("emitterHeight"), Out.EmitterHeightCm);
    Payload->TryGetNumberField(TEXT("seconds"), Out.Seconds);
    Out.VoiceBudget = FMath::Clamp(Out.VoiceBudget, 1, 64);
    Out.ListenerHeightCm = FMath::Clamp(Out.ListenerHeightCm, 50.0, 300.0);
    Out.ListenerSpacingCm = FMath::Clamp(Out.ListenerSpacingCm, 50.0, 2000.0);
    Out.CandidateSpacingCm = FMath::Clamp(Out.CandidateSpacingCm, 100.0, 5000.0);
    Out.EmitterHeightCm = FMath::Clamp(Out.EmitterHeightCm, 0.0, 2000.0);
    Out.Seconds = FMath::Clamp(Out.Seconds, 1.0, 300.0);
    const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
    if (!Payload->TryGetArrayField(TEXT("layers"), Layers) || Layers->Num() == 0)
    {
        OutError = TEXT("Give layers: each {name, sound, heard: {minDb, maxDb}} with optional anchors, zone, quietDb, radius, falloff, volumes, occlusion.");
        return false;
    }
    if (Layers->Num() > 16)
    {
        OutError = TEXT("At most 16 layers.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : *Layers)
    {
        const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
        if (!Object.IsValid())
        {
            OutError = TEXT("Each layer is an object.");
            return false;
        }
        FLayer Layer;
        FString SoundPath, Zone;
        if (!Object->TryGetStringField(TEXT("name"), Layer.Name) || Layer.Name.IsEmpty() || !Object->TryGetStringField(TEXT("sound"), SoundPath))
        {
            OutError = TEXT("Each layer needs a name and a sound (an asset path).");
            return false;
        }
        Layer.Name = FPaths::MakeValidFileName(Layer.Name, TEXT('_'));
        if (Out.Layers.ContainsByPredicate([&](const FLayer& Each) { return Each.Name == Layer.Name; }))
        {
            OutError = FString::Printf(TEXT("Two layers are named %s."), *Layer.Name);
            return false;
        }
        Layer.Sound = LoadObject<USoundBase>(nullptr, *SoundPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Layer.Sound)
        {
            OutError = FString::Printf(TEXT("No sound at %s (layer %s)."), *SoundPath, *Layer.Name);
            return false;
        }
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Layer.Sound)) // a redirector can lead outside the path asked
        {
            OutError = FString::Printf(TEXT("%s (layer %s) is outside this caller's paths. Nothing was read or changed."), *Layer.Sound->GetPathName(), *Layer.Name);
            OutCode = TEXT("PATH_NOT_PERMITTED");
            return false;
        }
        Layer.Spectrum = PowerSpectrum(Layer.Sound, Layer.SpectrumRate);
        Object->TryGetStringField(TEXT("anchors"), Layer.AnchorMatch);
        if (Object->TryGetStringField(TEXT("zone"), Zone) && !ReadZone(Zone, Layer.Zone))
        {
            OutError = FString::Printf(TEXT("Layer %s: zone is all, inside, outside or near."), *Layer.Name);
            return false;
        }
        if (Layer.Zone == EZone::Near && Layer.AnchorMatch.IsEmpty())
        {
            OutError = FString::Printf(TEXT("Layer %s: zone near needs anchors."), *Layer.Name);
            return false;
        }
        Object->TryGetNumberField(TEXT("near"), Layer.NearCm);
        const TSharedPtr<FJsonObject>* Heard = nullptr;
        if (Object->TryGetObjectField(TEXT("heard"), Heard))
        {
            (*Heard)->TryGetNumberField(TEXT("minDb"), Layer.MinDb);
            (*Heard)->TryGetNumberField(TEXT("maxDb"), Layer.MaxDb);
        }
        Object->TryGetNumberField(TEXT("quietDb"), Layer.QuietDb);
        Object->TryGetNumberField(TEXT("radius"), Layer.InnerCm);
        Object->TryGetNumberField(TEXT("falloff"), Layer.FalloffCm);
        Object->TryGetNumberField(TEXT("share"), Layer.Share);
        Object->TryGetBoolField(TEXT("occlusion"), Layer.bOcclusion);
        Object->TryGetNumberField(TEXT("occlusionVolume"), Layer.OcclusionVolume);
        Object->TryGetNumberField(TEXT("occlusionLpf"), Layer.OcclusionLpfHz);
        Object->TryGetBoolField(TEXT("ambientZones"), Layer.bAmbientZones);
        const TArray<TSharedPtr<FJsonValue>>* Volumes = nullptr;
        if (Object->TryGetArrayField(TEXT("volumes"), Volumes) && Volumes->Num() > 0)
        {
            Layer.Volumes.Reset();
            for (const TSharedPtr<FJsonValue>& Each : *Volumes)
            {
                const double V = Each.IsValid() ? Each->AsNumber() : 0.0;
                if (V > 0.0 && V <= 4.0)
                {
                    Layer.Volumes.AddUnique(V);
                }
            }
            if (Layer.Volumes.Num() == 0 || Layer.Volumes.Num() > 8)
            {
                OutError = FString::Printf(TEXT("Layer %s: volumes are 1 to 8 linear multipliers in (0, 4]."), *Layer.Name);
                return false;
            }
        }
        if (Layer.MinDb > Layer.MaxDb || Layer.QuietDb > Layer.MinDb)
        {
            OutError = FString::Printf(TEXT("Layer %s: quietDb <= minDb <= maxDb (they are %.1f, %.1f, %.1f)."), *Layer.Name, Layer.QuietDb, Layer.MinDb, Layer.MaxDb);
            return false;
        }
        Layer.InnerCm = FMath::Clamp(Layer.InnerCm, 0.0, 100000.0);
        Layer.FalloffCm = FMath::Clamp(Layer.FalloffCm, 100.0, 200000.0);
        Layer.NearCm = FMath::Clamp(Layer.NearCm, 0.0, 200000.0);
        Layer.Share = FMath::Clamp(Layer.Share, 0.0, 1.0);
        Layer.OcclusionVolume = FMath::Clamp(Layer.OcclusionVolume, 0.0, 1.0);
        Out.Layers.Add(MoveTemp(Layer));
    }
    return true;
}

FSoundAttenuationSettings Attenuation(const FLayer& Layer)
{
    FSoundAttenuationSettings S;
    S.bAttenuate = true;
    S.bSpatialize = true;
    S.AttenuationShape = EAttenuationShape::Sphere;
    S.AttenuationShapeExtents = FVector(Layer.InnerCm, 0.0, 0.0);
    S.FalloffDistance = float(Layer.FalloffCm);
    S.DistanceAlgorithm = EAttenuationDistanceModel::NaturalSound;
    S.FalloffMode = ENaturalSoundFalloffMode::Continues;
    S.dBAttenuationAtMax = -60.f;
    S.bEnableOcclusion = Layer.bOcclusion;
    S.OcclusionTraceChannel = ECC_Visibility;
    S.bUseComplexCollisionForOcclusion = false;
    S.OcclusionVolumeAttenuation = float(Layer.OcclusionVolume);
    S.OcclusionLowPassFilterFrequency = float(Layer.OcclusionLpfHz);
    return S;
}
} // namespace McpSoundscape
