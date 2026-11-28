// Copyright (c) 2025 EngineWire Contributors

// compile_soundscape and audit_soundscape: a level's ambience placed by a 0-1 program over listeners standing on its
// floors (McpSoundscape), each layer held to its band of levels in its zone and under its quiet level elsewhere,
// under a voice budget, as the engine hears it; written as Ambient Sound actors, then heard again from the actors
// themselves.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"

#include "Components/AudioComponent.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"

namespace McpAudioHandlers
{
namespace
{
FName SceneTag(const FString& Prefix) { return FName(*FString::Printf(TEXT("EngineWireSoundscape:%s"), *Prefix)); }

FName LayerTag(const FString& Layer) { return FName(*FString::Printf(TEXT("EngineWireSoundscapeLayer:%s"), *Layer)); }

// The voices the level plays: its Ambient Sounds tagged for this soundscape, read as the engine will play them.
TArray<McpSoundscape::FVoice> ReadVoices(UWorld* World, const McpSoundscape::FOptions& Options, TArray<FString>& OutNotes)
{
    TArray<McpSoundscape::FVoice> Out;
    const FName Scene = SceneTag(Options.Prefix);
    for (TActorIterator<AAmbientSound> It(World); It; ++It)
    {
        if (!It->Tags.Contains(Scene))
        {
            continue;
        }
        const UAudioComponent* Component = It->GetAudioComponent();
        McpSoundscape::FVoice Voice;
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
        Voice.Spectrum = Options.Layers[Voice.Layer].Spectrum;
        Voice.SpectrumRate = Options.Layers[Voice.Layer].SpectrumRate;
        Out.Add(Voice);
    }
    return Out;
}

TSharedPtr<FJsonObject> VectorJson(const FVector& V)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("x"), FMath::RoundToDouble(V.X));
    Out->SetNumberField(TEXT("y"), FMath::RoundToDouble(V.Y));
    Out->SetNumberField(TEXT("z"), FMath::RoundToDouble(V.Z));
    return Out;
}
} // namespace

bool HandleSoundscapeActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                             TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const bool bCompile = Lower == TEXT("compile_soundscape");
    if (!bCompile && Lower != TEXT("audit_soundscape"))
    {
        return false;
    }
    UWorld* World = McpAudioEditorWorldOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    McpSoundscape::FOptions Options;
    FString Error, Code = TEXT("INVALID_ARGUMENT");
    if (!McpSoundscape::ReadOptions(Payload, Options, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    McpSoundscape::FSite Site;
    if (!McpSoundscape::Survey(World, Options, Site, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetNumberField(TEXT("listeners"), Site.Listeners.Num());
    Resp->SetBoolField(TEXT("onNavmesh"), Site.bNavmesh);
    Resp->SetNumberField(TEXT("rooms"), Site.Air.Segmentation.Rooms.Num());
    TArray<TSharedPtr<FJsonValue>> Rules;
    int32 SolverFailed = 0;
    McpSoundscape::FPlacement Placement;
    if (bCompile)
    {
        if (!McpSoundscape::Place(World, Options, Site, Placement, Error, Code))
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code);
            return true;
        }
        FString Folder = TEXT("/Game/Audio/Soundscape");
        Payload->TryGetStringField(TEXT("folder"), Folder);
        Folder = Folder / Options.Prefix;
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Soundscape")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        TArray<AActor*> Old;
        for (TActorIterator<AAmbientSound> It(World); It; ++It)
        {
            if (It->Tags.Contains(SceneTag(Options.Prefix)))
            {
                Old.Add(*It);
            }
        }
        for (AActor* Actor : Old)
        {
            World->EditorDestroyActor(Actor, true);
        }
        Resp->SetNumberField(TEXT("removed"), Old.Num());
        // Per layer: its attenuation, and a sound class when the sound's own disagrees with whether the Audio
        // Volumes should apply (the class decides it, FActiveSound).
        TArray<USoundAttenuation*> Attenuations;
        TArray<USoundClass*> Classes;
        TArray<TSharedPtr<FJsonValue>> Assets;
        for (const McpSoundscape::FLayer& Layer : Options.Layers)
        {
            USoundAttenuation* Attenuation = McpAcousticPlace::FindOrCreate<USoundAttenuation>(Folder, FString::Printf(TEXT("ATT_%s"), *Layer.Name), Error, Code);
            if (!Attenuation)
            {
                Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
                return true;
            }
            Attenuation->Modify();
            Attenuation->Attenuation = McpSoundscape::Attenuation(Layer);
            Attenuation->MarkPackageDirty();
            SaveLoadedAssetThrottled(Attenuation, true);
            Attenuations.Add(Attenuation);
            Assets.Add(MakeShared<FJsonValueString>(Attenuation->GetPathName()));
            USoundClass* Class = nullptr;
            if (Layer.Sound->ShouldApplyInteriorVolumes() != Layer.bAmbientZones)
            {
                Class = McpAcousticPlace::FindOrCreate<USoundClass>(Folder, FString::Printf(TEXT("SC_%s"), *Layer.Name), Error, Code);
                if (!Class)
                {
                    Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
                    return true;
                }
                Class->Modify();
                Class->Properties.bApplyAmbientVolumes = Layer.bAmbientZones;
                USoundClass* Parent = Layer.Sound->GetSoundClass();
                Class->ParentClass = Parent != Class ? Parent : nullptr;
                Class->MarkPackageDirty();
                SaveLoadedAssetThrottled(Class, true);
                Assets.Add(MakeShared<FJsonValueString>(Class->GetPathName()));
            }
            Classes.Add(Class);
        }
        TArray<TSharedPtr<FJsonValue>> Placed;
        TArray<int32> Counts;
        Counts.Init(0, Options.Layers.Num());
        for (const McpSoundscape::FVoice& Voice : Placement.Voices)
        {
            const McpSoundscape::FLayer& Layer = Options.Layers[Voice.Layer];
            FActorSpawnParameters Spawn;
            Spawn.ObjectFlags = RF_Transactional;
            AAmbientSound* Actor = World->SpawnActor<AAmbientSound>(AAmbientSound::StaticClass(), Voice.At, FRotator::ZeroRotator, Spawn);
            UAudioComponent* Component = Actor ? Actor->GetAudioComponent() : nullptr;
            if (!Component)
            {
                Self->SendAutomationError(Socket, RequestId, TEXT("An Ambient Sound could not be spawned."), TEXT("SPAWN_FAILED"));
                return true;
            }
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
            Placed.Add(MakeShared<FJsonValueObject>(J));
        }
        Resp->SetArrayField(TEXT("emitters"), Placed);
        Resp->SetArrayField(TEXT("assets"), Assets);
        Transaction.DescribeInto(Resp);

        TSharedPtr<FJsonObject> Solver = MakeShared<FJsonObject>();
        Solver->SetStringField(TEXT("status"), Placement.Status);
        Solver->SetStringField(TEXT("phases"), Placement.Phases);
        Solver->SetNumberField(TEXT("objective"), Placement.Objective);
        Solver->SetNumberField(TEXT("bound"), Placement.Bound);
        Solver->SetNumberField(TEXT("seconds"), Placement.WallSeconds);
        Solver->SetNumberField(TEXT("candidates"), Placement.Candidates);
        Solver->SetNumberField(TEXT("variables"), Placement.Variables);
        Solver->SetNumberField(TEXT("constraints"), Placement.Constraints);
        Resp->SetObjectField(TEXT("solver"), Solver);
    }
    else
    {
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
    }

    TArray<FString> Notes;
    const TArray<McpSoundscape::FVoice> Voices = ReadVoices(World, Options, Notes);
    const McpSoundscape::FHeard Heard = McpSoundscape::Hear(World, Options, Site, Voices);
    int32 Failed = 0;
    TSharedPtr<FJsonObject> Verdict = McpSoundscape::Judge(Options, Heard, Failed);
    TArray<TSharedPtr<FJsonValue>> VerdictRules = Verdict->GetArrayField(TEXT("rules"));
    auto Rule = [&](const FString& Name, bool bPass, const FString& Detail)
    {
        TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("rule"), Name);
        R->SetBoolField(TEXT("pass"), bPass);
        R->SetStringField(TEXT("detail"), Detail);
        VerdictRules.Add(MakeShared<FJsonValueObject>(R));
        Failed += bPass ? 0 : 1;
    };
    Rule(TEXT("emitters"), Voices.Num() > 0 && Notes.Num() == 0,
         Notes.Num() > 0 ? FString::Join(Notes, TEXT("; ")) : FString::Printf(TEXT("%d Ambient Sounds of this soundscape play a layer's sound"), Voices.Num()));
    if (bCompile)
    {
        // The program's optimum, and what it predicted against what the placed actors are heard to give.
        const bool bOptimal = Placement.Status == TEXT("optimal");
        Rule(TEXT("solver"), bOptimal || Placement.Status == TEXT("feasible"),
             FString::Printf(TEXT("CP-SAT %s in %.1f s over %d candidate spots (%d variables, %d constraints): %s"), *Placement.Status, Placement.WallSeconds, Placement.Candidates,
                             Placement.Variables, Placement.Constraints, *Placement.Phases));
        TArray<FString> Mismatch;
        for (int32 L = 0; L < Options.Layers.Num(); ++L)
        {
            if (Placement.PredictedCovered[L] != Heard.Layers[L].Covered)
            {
                Mismatch.Add(FString::Printf(TEXT("%s predicted %d covered, heard %d"), *Options.Layers[L].Name, Placement.PredictedCovered[L], Heard.Layers[L].Covered));
            }
        }
        Rule(TEXT("model"), Mismatch.Num() == 0, Mismatch.Num() == 0 ? TEXT("every layer's coverage as the program predicted it, heard again from the placed actors") : FString::Join(Mismatch, TEXT("; ")));
    }
    Verdict->SetArrayField(TEXT("rules"), VerdictRules);
    Verdict->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
    Resp->SetObjectField(bCompile ? TEXT("proof") : TEXT("audit"), Verdict);
    Resp->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
    const FString Message = bCompile ? FString::Printf(TEXT("Placed %d emitters for %d layers (%s)"), Voices.Num(), Options.Layers.Num(), Failed == 0 ? TEXT("proof passes") : TEXT("proof fails"))
                                     : FString::Printf(TEXT("Soundscape audit %s (%d rules missed)"), Failed == 0 ? TEXT("passes") : TEXT("fails"), Failed);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
}
} // namespace McpAudioHandlers
