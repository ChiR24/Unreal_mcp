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
// The levels a layer is held to, dB re one emitter at volume 1 inside its radius: what voices can add up to (64 at
// volume 4 is +30 dB) above, the attenuation's -60 dB at its reach and what occlusion takes below. Their intensities
// in the program's units stay far inside what its integers hold (McpSoundscapePlace.cpp).
constexpr double LowestDb = -80.0, HighestDb = 20.0;
// The samples a layer's sound is read for its spectrum: about 11 minutes of 48 kHz stereo.
constexpr double MaxSpectrumSamples = 64.0 * 1024.0 * 1024.0;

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

// A sound's power spectrum, Welch-averaged over Hann windows of 4096 frames, each channel's power added (opposite
// channels do not cancel); a wave shorter than a window is read as one window padded with silence. Null (a flat
// spectrum) for a sound with no imported PCM to read (a MetaSound or a cue); false when the wave is too long to read.
bool PowerSpectrum(USoundBase* Sound, TSharedPtr<const TArray<double>>& OutSpectrum, double& OutRate, FString& OutError)
{
    OutRate = 48000.0;
    OutSpectrum.Reset();
#if WITH_EDITOR
    USoundWave* Wave = Cast<USoundWave>(Sound);
    if (!Wave)
    {
        return true;
    }
    // The samples across every channel; a sound past the limit is refused, the layer with it.
    const auto Fits = [Wave, &OutError](double Samples)
    {
        if (!(Samples <= MaxSpectrumSamples)) // mcp-cap: input the layer is refused; nothing is cut
        {
            OutError = FString::Printf(TEXT("%s holds %.0f million samples; a layer's sound is read for its spectrum up to %.0f million (about 11 minutes of 48 kHz stereo)."),
                                       *Wave->GetPathName(), Samples / 1e6, MaxSpectrumSamples / 1e6);
            return false;
        }
        return true;
    };
#if MCP_HAS_SOUNDWAVE_IMPORTED_SAMPLE_RATE_GETTER
    // Counted from the import before its PCM is copied, so a sound too long to read is never copied whole.
    if (!Fits(double(Wave->Duration) * Wave->GetImportedSampleRate() * FMath::Max(1, int32(Wave->NumChannels))))
    {
        return false;
    }
#endif
    TArray<uint8> Pcm;
    uint32 Rate = 0;
    uint16 Channels = 0;
    if (!Wave->GetImportedSoundWaveData(Pcm, Rate, Channels) || Rate == 0 || Channels == 0)
    {
        return true;
    }
#if !MCP_HAS_SOUNDWAVE_IMPORTED_SAMPLE_RATE_GETTER
    // An engine without the import's rate counts them on the PCM itself, once it is copied.
    if (!Fits(double(Pcm.Num()) / double(sizeof(int16))))
    {
        return false;
    }
#endif
    constexpr int32 N = 4096;
    const int16* Data = reinterpret_cast<const int16*>(Pcm.GetData());
    const int32 Frames = Pcm.Num() / int32(sizeof(int16)) / Channels;
    if (Frames == 0)
    {
        return true;
    }
    TSharedRef<TArray<double>> Out = MakeShared<TArray<double>>();
    Out->Init(0.0, N / 2 + 1);
    TArray<double> Re, Im;
    for (int32 Start = 0; Start == 0 || Start + N <= Frames; Start += N / 2)
    {
        for (int32 C = 0; C < Channels; ++C)
        {
            Re.Init(0.0, N);
            Im.Init(0.0, N);
            for (int32 I = 0; I < N && Start + I < Frames; ++I)
            {
                Re[I] = Data[(Start + I) * Channels + C] * (0.5 - 0.5 * FMath::Cos(2.0 * PI * I / N));
            }
            McpAudioFft::Transform(Re, Im, false);
            for (int32 K = 0; K <= N / 2; ++K)
            {
                (*Out)[K] += Re[K] * Re[K] + Im[K] * Im[K];
            }
        }
    }
    OutRate = double(Rate);
    OutSpectrum = Out;
#endif
    return true;
}

// The options every layer and the region share, each refused outside its range rather than moved into it.
bool ReadShared(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError)
{
    double Budget = Out.VoiceBudget;
    if (!ReadNumber(Payload, TEXT("voiceBudget"), 1.0, 64.0, true, Budget, OutError) || !ReadNumber(Payload, TEXT("listenerHeight"), 50.0, 300.0, false, Out.ListenerHeightCm, OutError) ||
        !ReadNumber(Payload, TEXT("listenerSpacing"), 50.0, 2000.0, false, Out.ListenerSpacingCm, OutError) ||
        !ReadNumber(Payload, TEXT("candidateSpacing"), 100.0, 5000.0, false, Out.CandidateSpacingCm, OutError) ||
        !ReadNumber(Payload, TEXT("emitterHeight"), 0.0, 2000.0, false, Out.EmitterHeightCm, OutError) || !ReadNumber(Payload, TEXT("seconds"), 1.0, 300.0, false, Out.Seconds, OutError))
    {
        return false;
    }
    Out.VoiceBudget = int32(Budget);
    return true;
}

// A layer's numbers: its zone's reach, its band and quiet level, its attenuation, occlusion and share.
bool ReadLayerNumbers(const TSharedPtr<FJsonObject>& Object, FLayer& Layer, FString& OutError)
{
    const FString Where = FString::Printf(TEXT("Layer %s: "), *Layer.Name);
    const TSharedPtr<FJsonObject>* Heard = nullptr;
    const TSharedPtr<FJsonObject> Band = Object->TryGetObjectField(TEXT("heard"), Heard) ? *Heard : nullptr;
    if (!ReadNumber(Object, TEXT("near"), 0.0, 200000.0, false, Layer.NearCm, OutError, Where) || !ReadNumber(Band, TEXT("minDb"), LowestDb, HighestDb, false, Layer.MinDb, OutError, Where) ||
        !ReadNumber(Band, TEXT("maxDb"), LowestDb, HighestDb, false, Layer.MaxDb, OutError, Where) ||
        !ReadNumber(Object, TEXT("quietDb"), LowestDb, HighestDb, false, Layer.QuietDb, OutError, Where) ||
        !ReadNumber(Object, TEXT("radius"), 0.0, 100000.0, false, Layer.InnerCm, OutError, Where) ||
        !ReadNumber(Object, TEXT("falloff"), 100.0, 200000.0, false, Layer.FalloffCm, OutError, Where) || !ReadNumber(Object, TEXT("share"), 0.0, 1.0, false, Layer.Share, OutError, Where) ||
        !ReadNumber(Object, TEXT("occlusionVolume"), 0.0, 1.0, false, Layer.OcclusionVolume, OutError, Where) ||
        !ReadNumber(Object, TEXT("occlusionLpf"), 0.0, double(MAX_FILTER_FREQUENCY), false, Layer.OcclusionLpfHz, OutError, Where))
    {
        return false;
    }
    if (Layer.MinDb > Layer.MaxDb || Layer.QuietDb > Layer.MinDb)
    {
        OutError = FString::Printf(TEXT("%squietDb <= minDb <= maxDb (they are %.1f, %.1f, %.1f)."), *Where, Layer.QuietDb, Layer.MinDb, Layer.MaxDb);
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Volumes = nullptr;
    if (!Object->HasField(TEXT("volumes")))
    {
        return true;
    }
    // Given, every entry is a volume the emitters may take: none is dropped and the default does not stand in for them.
    if (!Object->TryGetArrayField(TEXT("volumes"), Volumes) || Volumes->Num() < 1 || Volumes->Num() > 8)
    {
        OutError = FString::Printf(TEXT("%svolumes is 1 to 8 linear multipliers, each from 0.01 to 4."), *Where);
        return false;
    }
    Layer.Volumes.Reset();
    for (int32 I = 0; I < Volumes->Num(); ++I)
    {
        double V = 0.0;
        const TSharedPtr<FJsonValue>& Each = (*Volumes)[I];
        if (!Each.IsValid() || Each->Type != EJson::Number || !Each->TryGetNumber(V) || !(V >= 0.01 && V <= 4.0))
        {
            OutError = FString::Printf(TEXT("%svolumes[%d] is not a linear multiplier from 0.01 to 4."), *Where, I);
            return false;
        }
        Layer.Volumes.AddUnique(V);
    }
    return true;
}
} // namespace

bool ReadOptions(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError, FString& OutCode)
{
    if (!McpAcousticAnalysis::ReadOptions(Payload, Out.Region, OutError) || !ReadShared(Payload, Out, OutError))
    {
        return false;
    }
    Out.Region.Prefix = TEXT("Soundscape");
    Payload->TryGetStringField(TEXT("prefix"), Out.Prefix);
    Out.Prefix = FPaths::MakeValidFileName(Out.Prefix, TEXT('_'));
    if (Out.Prefix.IsEmpty())
    {
        OutError = TEXT("prefix names the soundscape (its emitters' tag and its assets' folder): give a non-empty one.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
    if (!Payload->TryGetArrayField(TEXT("layers"), Layers) || Layers->Num() == 0)
    {
        OutError = TEXT("Give layers: each {name, sound, heard: {minDb, maxDb}} with optional anchors, zone, quietDb, radius, falloff, volumes, occlusion.");
        return false;
    }
    if (Layers->Num() > 16) // mcp-cap: input the call is refused; nothing is cut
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
            OutCode = TEXT("ASSET_NOT_FOUND"); // as a stem, a one-shot or a mesh that is not there
            return false;
        }
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Layer.Sound)) // a redirector can lead outside the path asked
        {
            // Named as asked: where a redirector at SoundPath leads may be a path the caller may not see.
            OutError = FString::Printf(TEXT("The sound at %s (layer %s) leads outside this caller's paths. Nothing was read or changed."), *SoundPath, *Layer.Name);
            OutCode = TEXT("PATH_NOT_PERMITTED");
            return false;
        }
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
        Object->TryGetBoolField(TEXT("occlusion"), Layer.bOcclusion);
        Object->TryGetBoolField(TEXT("ambientZones"), Layer.bAmbientZones);
        if (!ReadLayerNumbers(Object, Layer, OutError) || !PowerSpectrum(Layer.Sound, Layer.Spectrum, Layer.SpectrumRate, OutError))
        {
            return false;
        }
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
