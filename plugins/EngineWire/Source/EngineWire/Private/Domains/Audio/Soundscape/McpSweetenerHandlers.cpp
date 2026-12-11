// Copyright (c) 2025 EngineWire Contributors

// compile_sweeteners, audit_sweeteners and play_sweeteners: a soundscape's one-shots as a seeded Bernoulli process on
// a clock (McpSweeteners), written as a looping MetaSound and placed as Ambient Sounds that each set their own Seed
// (at given spots, or on a bed layer's emitters), proven by renders at each emitter's seed against the engine's own
// coin and picker replayed and by the replays' statistics (from the core ticker, McpSweetenerLatent; a compile's on a
// probe, before its asset is written and its emitters placed), and played on a Quartz clock from its next beat.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#include "Components/AudioComponent.h"
#include "EngineUtils.h"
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
    double Seconds = 30.0, Hours = 1.0;
    Payload->TryGetNumberField(TEXT("auditSeconds"), Seconds);
    Payload->TryGetNumberField(TEXT("statsHours"), Hours);
    Seconds = FMath::Clamp(Seconds, 1.0, 600.0);
    Hours = FMath::Clamp(Hours, 0.01, 24.0);
    if (bCompile)
    {
        McpSweetenerSteps::FPlan Plan;
        if (!Spots(World, Payload, Plan.At, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // Refused before anything renders: the emitters a rerun replaces must be the caller's to remove, and the asset
        // the caller's to write (engine content, the caller's paths, another kind of asset there).
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAmbientSound::StaticClass(), McpSweetenerSteps::SceneTag(Prefix), Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        if (!McpAcousticPlace::CheckOutput<UMetaSoundSource>(FPackageName::GetLongPackagePath(AssetPath), Name, Error, Code))
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
            return true;
        }
        double Base = 1.0;
        Payload->TryGetNumberField(TEXT("seed"), Base);
        Payload->TryGetNumberField(TEXT("radius"), Plan.Radius);
        Payload->TryGetNumberField(TEXT("falloff"), Plan.Falloff);
        Payload->TryGetNumberField(TEXT("volume"), Plan.Volume);
        Plan.World = World;
        Plan.AssetPath = AssetPath;
        Plan.Prefix = Prefix;
        Plan.Seeds = McpSweeteners::Seeds(int32(Base), Plan.At.Num());
        Plan.SeedDefault = McpSweeteners::Seeds(int32(Base), 1)[0];
        Plan.Untouched = Sound ? FString::Printf(TEXT(" %s and the level's emitters were left as they were."), *Sound->GetPathName()) : FString(TEXT(" Nothing was created or placed."));
        // The graph is proven on a probe with the asset's rates, at the seeds the emitters will set; the asset is written
        // and the emitters placed once it has rendered (McpSweetenerLatent.cpp): the game thread is not held.
        UMetaSoundSource* Probe = McpMetaSoundRender::MakeProbe(TEXT("SweetenerProbe"), Sound);
        Plan.Rates = McpMetaSoundRender::RatesOf(*Probe, Spec.Sounds[0].SampleRate);
        McpSweeteners::FWritten Written;
        if (!McpSweeteners::Write(*Probe, Spec, Plan.SeedDefault, Error) || !McpSweeteners::ReadBack(*Probe, Written, Error))
        {
            Probe->MarkAsGarbage();
            Self->SendAutomationError(Socket, RequestId, Error + Plan.Untouched, TEXT("WRITE_FAILED"));
            return true;
        }
        McpSweetenerSteps::CompileLater(Self, RequestId, Socket, TEXT("manage_audio ") + Lower, *Probe, MoveTemp(Spec), Written, MoveTemp(Plan), Seconds, Hours, Resp);
        return true;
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
    // Proved from the core ticker and answered once the renders are in (McpSweetenerLatent.cpp): the game thread is not held.
    McpSweetenerSteps::AuditLater(Self, RequestId, Socket, TEXT("manage_audio ") + Lower, *Sound, MoveTemp(Spec), Written, McpSweetenerSteps::Emitters(World, Prefix), Seconds, Hours, Resp);
    return true;
#else
    Self->SendAutomationError(Socket, RequestId, TEXT("Sweeteners are written and played with the MetaSound document builder of UE 5.5 or later."), TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
#endif
}
} // namespace McpAudioHandlers
