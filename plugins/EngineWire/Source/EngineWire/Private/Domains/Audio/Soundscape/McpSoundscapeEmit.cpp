// Copyright (c) 2025 EngineWire Contributors

// The soundscape in the level: each layer's emitters placed as Ambient Sound actors tagged with the soundscape's prefix
// and the layer (its assets are McpSoundscapeAssets.cpp's), and the tagged actors read back as the engine will play them.

#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Components/AudioComponent.h"
#include "EngineUtils.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"

namespace McpSoundscape
{
namespace
{
FName LayerTag(const FString& Layer) { return FName(*FString::Printf(TEXT("EngineWireSoundscapeLayer:%s"), *Layer)); }

TSharedPtr<FJsonObject> VectorJson(const FVector& V)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("x"), FMath::RoundToDouble(V.X));
    Out->SetNumberField(TEXT("y"), FMath::RoundToDouble(V.Y));
    Out->SetNumberField(TEXT("z"), FMath::RoundToDouble(V.Z));
    return Out;
}
} // namespace

FName SceneTag(const FString& Prefix) { return FName(*FString::Printf(TEXT("EngineWireSoundscape:%s"), *Prefix)); }

TArray<FVoice> ReadVoices(UWorld* World, const FOptions& Options, TArray<FString>& OutNotes)
{
    TArray<FVoice> Out;
    const FName Scene = SceneTag(Options.Prefix);
    for (TActorIterator<AAmbientSound> It(World); It; ++It)
    {
        if (!It->Tags.Contains(Scene))
        {
            continue;
        }
        const UAudioComponent* Component = It->GetAudioComponent();
        FVoice Voice;
        for (int32 L = 0; L < Options.Layers.Num(); ++L)
        {
            if (It->Tags.Contains(LayerTag(Options.Layers[L].Name)))
            {
                Voice.Layer = L;
            }
        }
        if (!Component || !Component->Sound || Voice.Layer == INDEX_NONE)
        {
            OutNotes.Add(FString::Printf(TEXT("%s plays no sound of a given layer"), *It->GetActorLabel()));
            continue;
        }
        // The layer's levels and its sound's spectrum are what it is judged by: another sound in its place is not it.
        const FLayer& Layer = Options.Layers[Voice.Layer];
        if (Component->Sound != Layer.Sound)
        {
            // A sound outside the caller's paths is not named.
            const FString Playing = McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Component->Sound) ? Component->Sound->GetPathName() : FString(TEXT("another sound"));
            OutNotes.Add(FString::Printf(TEXT("%s plays %s, not layer %s's %s"), *It->GetActorLabel(), *Playing, *Layer.Name, *Layer.Sound->GetPathName()));
            continue;
        }
        // The audit hears what starts with the level: an emitter that does not start by itself plays only when
        // something else starts it, which the audit does not model.
        if (!Component->bAutoActivate)
        {
            OutNotes.Add(FString::Printf(TEXT("%s does not start by itself (Auto Activate is off): not counted"), *It->GetActorLabel()));
            continue;
        }
        Voice.At = Component->GetComponentLocation();
        if (const FSoundAttenuationSettings* Settings = Component->GetAttenuationSettingsToApply())
        {
            Voice.Settings = *Settings;
        }
        else
        {
            Voice.Settings.bAttenuate = false;
            Voice.Settings.bEnableOcclusion = false;
        }
        Voice.Volume = Component->VolumeMultiplier;
        Voice.bInterior = Component->SoundClassOverride ? bool(Component->SoundClassOverride->Properties.bApplyAmbientVolumes) : Component->Sound->ShouldApplyInteriorVolumes();
        Voice.Owner = *It;
        Voice.Spectrum = Layer.Spectrum;
        Voice.SpectrumRate = Layer.SpectrumRate;
        Out.Add(Voice);
    }
    return Out;
}

bool Emit(UWorld* World, const FOptions& Options, const FPlacement& Placement, const TArray<USoundAttenuation*>& Attenuations, const TArray<USoundClass*>& Classes,
          McpAcousticPlace::FReplacement& Replacement, TArray<TSharedPtr<FJsonValue>>& OutPlaced, FString& OutError)
{
    TArray<int32> Counts;
    Counts.Init(0, Options.Layers.Num());
    for (const FVoice& Voice : Placement.Voices)
    {
        const FLayer& Layer = Options.Layers[Voice.Layer];
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transactional;
        AAmbientSound* Actor = World->SpawnActor<AAmbientSound>(AAmbientSound::StaticClass(), Voice.At, FRotator::ZeroRotator, Spawn);
        UAudioComponent* Component = Actor ? Actor->GetAudioComponent() : nullptr;
        if (!Component)
        {
            OutError = TEXT("An Ambient Sound could not be spawned; the earlier emitters were kept.");
            return false;
        }
        Replacement.Add(Actor);
        Actor->SetActorLabel(FString::Printf(TEXT("%s_%s_%02d"), *Options.Prefix, *Layer.Name, ++Counts[Voice.Layer]));
        Actor->Tags.Add(SceneTag(Options.Prefix));
        Actor->Tags.Add(LayerTag(Layer.Name));
        Component->SetSound(Layer.Sound);
        Component->bOverrideAttenuation = false;
        Component->AttenuationSettings = Attenuations[Voice.Layer];
        Component->VolumeMultiplier = float(Voice.Volume);
        Component->SoundClassOverride = Classes[Voice.Layer];
        Component->bAutoActivate = true;
        TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("actor"), Actor->GetActorLabel());
        J->SetStringField(TEXT("layer"), Layer.Name);
        J->SetObjectField(TEXT("location"), VectorJson(Voice.At));
        J->SetNumberField(TEXT("volume"), Voice.Volume);
        OutPlaced.Add(MakeShared<FJsonValueObject>(J));
    }
    return true;
}
} // namespace McpSoundscape
