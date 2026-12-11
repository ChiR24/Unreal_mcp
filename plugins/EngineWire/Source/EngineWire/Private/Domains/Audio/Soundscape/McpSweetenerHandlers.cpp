// Copyright (c) 2025 EngineWire Contributors

// compile_sweeteners, audit_sweeteners and play_sweeteners: a soundscape's one-shots as a seeded Bernoulli process on
// a clock (McpSweeteners), written as a looping MetaSound and placed as Ambient Sounds that each set their own Seed
// (at given spots, or on a bed layer's emitters), proven by renders at each emitter's seed against the engine's own
// coin and picker replayed and by the replays' statistics, and played on a Quartz clock from its next beat.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#include "Components/AudioComponent.h"
#include "EngineUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Sound/AmbientSound.h"

namespace McpAudioHandlers
{
namespace
{
#if MCP_HAS_SWEETENERS
// The spots to place: locations [{x, y, z}], or the emitters of a bed layer (soundscape {prefix, layer}).
bool Spots(UWorld* World, const TSharedPtr<FJsonObject>& Payload, TArray<FVector>& Out, FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* Locations = nullptr;
    const TSharedPtr<FJsonObject>* Bed = nullptr;
    if (Payload->TryGetArrayField(TEXT("locations"), Locations) && Locations)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Locations)
        {
            const TSharedPtr<FJsonObject>* At = nullptr;
            if (Value->TryGetObject(At) && At)
            {
                Out.Add(FVector((*At)->GetNumberField(TEXT("x")), (*At)->GetNumberField(TEXT("y")), (*At)->GetNumberField(TEXT("z"))));
            }
        }
    }
    else if (Payload->TryGetObjectField(TEXT("soundscape"), Bed) && Bed)
    {
        const FName Scene(*FString::Printf(TEXT("EngineWireSoundscape:%s"), *(*Bed)->GetStringField(TEXT("prefix"))));
        const FName Layer(*FString::Printf(TEXT("EngineWireSoundscapeLayer:%s"), *(*Bed)->GetStringField(TEXT("layer"))));
        for (TActorIterator<AAmbientSound> It(World); It; ++It)
        {
            if (It->Tags.Contains(Scene) && It->Tags.Contains(Layer))
            {
                Out.Add(It->GetActorLocation());
            }
        }
    }
    if (Out.Num() == 0 || Out.Num() > 32)
    {
        OutError = Out.Num() ? TEXT("At most 32 sweetener emitters.") : TEXT("locations [{x, y, z}] or soundscape {prefix, layer} (a bed layer's emitters) places the sweeteners; none found.");
        return false;
    }
    return true;
}

// The emitters at At, each added to Replacement as it is placed; false with OutError when one cannot be spawned.
bool Place(UWorld* World, UMetaSoundSource* Sound, const TSharedPtr<FJsonObject>& Payload, const FString& Prefix, const TArray<FVector>& At,
           McpAcousticPlace::FReplacement& Replacement, TArray<TSharedPtr<FJsonValue>>& OutPlaced, FString& OutError)
{
    double Base = 1.0, Radius = 400.0, Falloff = 3000.0, Volume = 1.0;
    Payload->TryGetNumberField(TEXT("seed"), Base);
    Payload->TryGetNumberField(TEXT("radius"), Radius);
    Payload->TryGetNumberField(TEXT("falloff"), Falloff);
    Payload->TryGetNumberField(TEXT("volume"), Volume);
    const TArray<int32> Seeds = McpSweeteners::Seeds(int32(Base), At.Num());
    for (int32 I = 0; I < At.Num(); ++I)
    {
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transactional;
        AAmbientSound* Actor = World->SpawnActor<AAmbientSound>(AAmbientSound::StaticClass(), At[I], FRotator::ZeroRotator, Spawn);
        UAudioComponent* Component = Actor ? Actor->GetAudioComponent() : nullptr;
        if (!Component)
        {
            OutError = TEXT("A sweetener emitter could not be spawned; the earlier emitters were kept.");
            return false;
        }
        Replacement.Add(Actor);
        Actor->SetActorLabel(FString::Printf(TEXT("%s_%02d"), *Prefix, I + 1));
        Actor->Tags.Add(McpSweetenerSteps::SceneTag(Prefix));
        Component->SetSound(Sound);
        Component->bOverrideAttenuation = true;
        Component->AttenuationOverrides.bAttenuate = true;
        Component->AttenuationOverrides.bSpatialize = true;
        Component->AttenuationOverrides.AttenuationShape = EAttenuationShape::Sphere;
        Component->AttenuationOverrides.AttenuationShapeExtents = FVector(FMath::Max(0.0, Radius), 0.0, 0.0);
        Component->AttenuationOverrides.FalloffDistance = float(FMath::Max(1.0, Falloff));
        Component->VolumeMultiplier = float(FMath::Clamp(Volume, 0.0, 4.0));
        Component->DefaultParameters.Add(FAudioParameter(McpSweeteners::SeedInput, Seeds[I]));
        Component->bAutoActivate = true;
        TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("actor"), Actor->GetActorLabel());
        J->SetNumberField(TEXT("seed"), Seeds[I]);
        J->SetNumberField(TEXT("x"), FMath::RoundToDouble(At[I].X));
        J->SetNumberField(TEXT("y"), FMath::RoundToDouble(At[I].Y));
        J->SetNumberField(TEXT("z"), FMath::RoundToDouble(At[I].Z));
        OutPlaced.Add(MakeShared<FJsonValueObject>(J));
    }
    return true;
}

#endif
} // namespace

bool HandleSweetenerActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const bool bCompile = Lower == TEXT("compile_sweeteners"), bAudit = Lower == TEXT("audit_sweeteners"), bPlay = Lower == TEXT("play_sweeteners");
    if (!bCompile && !bAudit && !bPlay)
    {
        return false;
    }
    UWorld* World = McpAudioOwnLevelOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
#if MCP_HAS_SWEETENERS
    FString Error, Code, Prefix = TEXT("Sweeteners");
    Payload->TryGetStringField(TEXT("prefix"), Prefix);
    McpSweeteners::FSpec Spec;
    if (bCompile && !McpSweetenerSteps::ReadSpec(Payload, true, Spec, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    FString AssetPath = Spec.Sounds.Num() ? FString::Printf(TEXT("/Game/Audio/Sweeteners/MS_%s_Sweeteners"), *FPaths::MakeValidFileName(FPaths::GetBaseFilename(Spec.Sounds[0].Path), TEXT('_'))) : FString();
    Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
    const FString Name = FPackageName::GetShortName(AssetPath);
    UMetaSoundSource* Sound = AssetPath.IsEmpty() ? nullptr : LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    if (bCompile)
    {
        TArray<FVector> At;
        if (!Spots(World, Payload, At, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // The emitters a rerun replaces must be the caller's to remove; they go once the new ones stand.
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAmbientSound::StaticClass(), McpSweetenerSteps::SceneTag(Prefix), Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Sweeteners")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        const bool bExisted = Sound != nullptr;
        Sound = McpAcousticPlace::FindOrCreate<UMetaSoundSource>(FPackageName::GetLongPackagePath(AssetPath), Name, Error, Code);
        if (!Sound)
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
            return true;
        }
        if (!bExisted)
        {
            TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
            FMetaSoundFrontendDocumentBuilder Builder(Document);
            Builder.InitDocument();
            FAssetRegistryModule::AssetCreated(Sound);
        }
        double Base = 1.0;
        Payload->TryGetNumberField(TEXT("seed"), Base);
        if (!McpSweeteners::Write(*Sound, Spec, McpSweeteners::Seeds(int32(Base), 1)[0], Error))
        {
            const FString Undone = McpAcousticPlace::TakeBack(Transaction, *Sound, !bExisted);
            Self->SendAutomationError(Socket, RequestId, Error + Undone, TEXT("WRITE_FAILED"));
            return true;
        }
        if (!McpAcousticPlace::SaveAll({Sound}, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + TEXT(" The level's emitters were not changed."), TEXT("SAVE_FAILED"));
            return true;
        }
        McpAcousticPlace::FReplacement Replacement(World, Old);
        TArray<TSharedPtr<FJsonValue>> Placed;
        if (!Place(World, Sound, Payload, Prefix, At, Replacement, Placed, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("SPAWN_FAILED"));
            return true;
        }
        Resp->SetNumberField(TEXT("removed"), Replacement.Commit());
        Resp->SetArrayField(TEXT("emitters"), Placed);
        Transaction.DescribeInto(Resp);
    }
    McpSweeteners::FWritten Written;
    if (!Sound || !McpSweeteners::ReadBack(*Sound, Written, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Sound ? Error : FString::Printf(TEXT("No MetaSound source at '%s' (assetPath)."), *AssetPath), Sound ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
        return true;
    }
    if (bPlay)
    {
        PlaySweeteners(Self, RequestId, World, Payload, Prefix, Written.PeriodS, Socket);
        return true;
    }
    if (bAudit)
    {
        // What the graph holds is the spec, unless the request asks for something to hold it to.
        Spec.PeriodS = double(float(Written.PeriodS));
        Spec.RatePerMinute = 60.0 * Written.Probability / FMath::Max(1e-6, Spec.PeriodS);
        Spec.Weights = Written.Weights;
        Spec.NoRepeats = Written.NoRepeats;
        if (!McpSweetenerSteps::ReadSpec(Payload, false, Spec, Error, Code) || (Spec.Sounds.Num() == 0 && !McpSweetenerSteps::SoundsFromGraph(Written, Spec, Error, Code)))
        {
            Self->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString(TEXT("The graph names no one-shot to audit.")) : Error, Code.IsEmpty() ? FString(TEXT("INVALID_ARGUMENT")) : Code);
            return true;
        }
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
    }
    double Seconds = 30.0, Hours = 1.0;
    Payload->TryGetNumberField(TEXT("auditSeconds"), Seconds);
    Payload->TryGetNumberField(TEXT("statsHours"), Hours);
    McpSweetenerSteps::FProof Proof;
    if (!McpSweetenerSteps::Prove(*Sound, Spec, Written, McpSweetenerSteps::Emitters(World, Prefix), FMath::Clamp(Seconds, 1.0, 600.0), FMath::Clamp(Hours, 0.01, 24.0), Proof, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("RENDER_FAILED"));
        return true;
    }
    Resp->SetObjectField(bCompile ? TEXT("proof") : TEXT("audit"), McpSweetenerSteps::ProofJson(Proof));
    Resp->SetStringField(TEXT("assetPath"), Sound->GetPathName());
    Resp->SetStringField(TEXT("seedInput"), McpSweeteners::SeedInput.ToString());
    Resp->SetNumberField(TEXT("probability"), McpMusicSteps::Round(Written.Probability, 1e-7));
    Resp->SetNumberField(TEXT("tickSeconds"), McpMusicSteps::Round(Written.PeriodS, 1e-6));
    const int32 Count = McpSweetenerSteps::Emitters(World, Prefix).Num();
    const FString Message = FString::Printf(TEXT("%s: %d one-shots, %.2f a minute on a %.3f s tick, %d emitters; %s %s (%d rules missed)."), *Sound->GetPathName(), Spec.Sounds.Num(), Spec.RatePerMinute,
                                            Spec.PeriodS, Count, bCompile ? TEXT("proof") : TEXT("audit"), Proof.Failed == 0 ? TEXT("pass") : TEXT("fail"), Proof.Failed);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
#else
    Self->SendAutomationError(Socket, RequestId, TEXT("Sweeteners are written and played with the MetaSound document builder of UE 5.5 or later."), TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
#endif
}
} // namespace McpAudioHandlers
