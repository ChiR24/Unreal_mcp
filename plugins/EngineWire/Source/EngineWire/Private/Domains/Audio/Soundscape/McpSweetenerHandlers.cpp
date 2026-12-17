// Copyright (c) 2025 EngineWire Contributors

// compile_sweeteners, audit_sweeteners and play_sweeteners: a soundscape's one-shots as a seeded Bernoulli process on
// a clock (McpSweeteners), written as a looping MetaSound and placed as Ambient Sounds that each set their own Seed
// (at given spots, or on a bed layer's emitters), proven by renders at each emitter's seed against the engine's own
// coin and picker replayed and by the replays' statistics (from the core ticker, McpSweetenerLatent; a compile's on a
// probe, before its asset is written and its emitters placed), and played on a Quartz clock from its next beat.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Modal/McpAudioGuards.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"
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
        for (int32 I = 0; I < Locations->Num(); ++I)
        {
            const TSharedPtr<FJsonObject>* At = nullptr;
            FVector Spot;
            if (!(*Locations)[I].IsValid() || !(*Locations)[I]->TryGetObject(At) || !At || !(*At)->TryGetNumberField(TEXT("x"), Spot.X) || !(*At)->TryGetNumberField(TEXT("y"), Spot.Y) ||
                !(*At)->TryGetNumberField(TEXT("z"), Spot.Z) || Spot.ContainsNaN())
            {
                OutError = FString::Printf(TEXT("locations[%d] is {x, y, z}, three finite numbers (cm)."), I);
                return false;
            }
            Out.Add(Spot);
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
    if (Out.Num() == 0 || Out.Num() > McpSweeteners::MaxEmitters) // mcp-cap: input the call is refused; nothing is cut
    {
        OutError = Out.Num() ? FString::Printf(TEXT("%d spots: at most %d sweetener emitters."), Out.Num(), McpSweeteners::MaxEmitters)
                             : FString(TEXT("locations [{x, y, z}] or soundscape {prefix, layer} (a bed layer's emitters) places the sweeteners; none found."));
        return false;
    }
    return true;
}

// The graph's tick as the replay reads it (a float, set on its Trigger Repeat): one outside the range a compile writes,
// or none it can read, is refused before anything is played or proven.
bool GraphTick(const McpSweeteners::FWritten& Written, FString& OutError)
{
    if (float(Written.PeriodS) >= 0.02f && float(Written.PeriodS) <= 10.0f)
    {
        return true;
    }
    OutError = FString::Printf(TEXT("The graph's tick (%.6g s) is not one the replay reads (0.02 to 10 s, set on its one Trigger Repeat)%s%s."), Written.PeriodS,
                               Written.Notes.Num() ? TEXT(": ") : TEXT(""), *FString::Join(Written.Notes, TEXT("; ")));
    return false;
}

#endif

// The three actions; bClockRead: a play that has given a stopped clock its time to start (AwaitClock).
bool Handle(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bClockRead)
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
    // Every number is refused outside its range before anything is read or rendered (none is moved into it).
    double Seconds = 30.0, Hours = 1.0;
    if (Prefix.IsEmpty() || !McpSoundscape::ReadNumber(Payload, TEXT("auditSeconds"), 1.0, 600.0, false, Seconds, Error) ||
        !McpSoundscape::ReadNumber(Payload, TEXT("statsHours"), 0.01, 24.0, false, Hours, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Prefix.IsEmpty() ? FString(TEXT("prefix names the emitters: give a non-empty one.")) : Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    McpSweeteners::FSpec Spec;
    if (bCompile && !McpSweetenerSteps::ReadSpec(Payload, true, Spec, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    // By default under the open map's own folder, so two maps' sweeteners keep their own assets; the package path a
    // compile answers with, or the object path, names the same asset.
    FString AssetPath = Spec.Sounds.Num() ? FString::Printf(TEXT("/Game/Audio/Sweeteners/%s/MS_%s_Sweeteners"), *McpSoundscape::MapFolder(*World),
                                                            *FPaths::MakeValidFileName(FPaths::GetBaseFilename(Spec.Sounds[0].Path), TEXT('_')))
                                          : FString();
    Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
    AssetPath = AssetPath.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(AssetPath) : AssetPath;
    const FString Name = FPackageName::GetShortName(AssetPath);
    UMetaSoundSource* Sound = AssetPath.IsEmpty() ? nullptr : LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    int32 Ticks = 0;
    if (bCompile)
    {
        McpSweetenerSteps::FPlan Plan;
        double Base = 1.0;
        if (!Spots(World, Payload, Plan.At, Error) || !McpSoundscape::ReadNumber(Payload, TEXT("seed"), double(MIN_int32), double(MAX_int32), true, Base, Error) ||
            !McpSoundscape::ReadNumber(Payload, TEXT("radius"), 0.0, 100000.0, false, Plan.Radius, Error) ||
            !McpSoundscape::ReadNumber(Payload, TEXT("falloff"), 1.0, 200000.0, false, Plan.Falloff, Error) ||
            !McpSoundscape::ReadNumber(Payload, TEXT("volume"), 0.0, 4.0, false, Plan.Volume, Error) || !McpSweeteners::StatsTicks(Hours, double(float(Spec.PeriodS)), Ticks, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // Refused before anything renders: the emitters a rerun replaces must be the caller's to remove, and the asset
        // the caller's to write (engine content, the caller's paths, another kind of asset there, one this prefix's
        // compile in this map did not make or with unsaved changes: McpSweetenerSteps::Outputs).
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAmbientSound::StaticClass(), McpSweetenerSteps::SceneTag(Prefix), Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        if (!McpAudioOutputs::FOutputs(McpSweetenerSteps::OutputOwner(*World, Prefix)).Check(FPackageName::GetLongPackagePath(AssetPath), Name, UMetaSoundSource::StaticClass(), Error, Code) ||
            (Sound && !McpSweetenerSteps::CheckExisting(*World, *Sound, Prefix, Error, Code)))
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
            return true;
        }
        Plan.World = World;
        Plan.Level = World->GetCurrentLevel();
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
    // What an audit plays and a play starts must be the caller's to read: the source a redirector at assetPath leads to,
    // and everything its graph reaches (McpAudioGuards::PermitsPlaying).
    if (Sound && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Sound))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The MetaSound at %s is outside this caller's paths. Nothing was played."), *AssetPath), TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    if (Sound && !McpAudioGuards::PermitsPlaying(McpMusicGraph::Job(*Sound, 48000.0, 1, TArray<McpMusicCheck::FRequest>()), Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    McpSweeteners::FWritten Written;
    if (!Sound || !McpSweeteners::ReadBack(*Sound, Written, Error) || !GraphTick(Written, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Sound ? Error : FString::Printf(TEXT("No MetaSound source at '%s' (assetPath)."), *AssetPath), Sound ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
        return true;
    }
    // The emitters of the prefix must be this asset's: another asset's would be restarted (or proven) on this one's tick.
    const TArray<McpSweetenerSteps::FEmitter> Placed = McpSweetenerSteps::Emitters(World, Prefix);
    TArray<FString> Others;
    for (const McpSweetenerSteps::FEmitter& Each : Placed)
    {
        const UAudioComponent* Component = Each.Actor->GetAudioComponent();
        if (bPlay && (!Component || Component->Sound != Sound))
        {
            Others.Add(Each.Actor->GetActorLabel());
        }
    }
    if (Others.Num() > 0 || Placed.Num() > McpSweeteners::MaxEmitters) // mcp-cap: input the call is refused; nothing is cut
    {
        Self->SendAutomationError(Socket, RequestId,
                                  Others.Num() ? FString::Printf(TEXT("%s, tagged for prefix %s, play another sound than %s: give the prefix of its emitters. No emitter was started."),
                                                                 *FString::Join(Others, TEXT(", ")), *Prefix, *AssetPath)
                                               : FString::Printf(TEXT("%d emitters carry prefix %s; a proof reads at most %d."), Placed.Num(), *Prefix, McpSweeteners::MaxEmitters),
                                  TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (bPlay)
    {
        // A clock started just before this call reads stopped until the audio renderer takes its start: the call waits for
        // it, then runs again with everything read anew, and only a clock still stopped is refused (PlaySweeteners).
        if (!bClockRead &&
            McpSweetenerSteps::AwaitClock(Self, RequestId, *World, Payload, [RequestId, Lower, Payload, Socket](UEngineWireSubsystem& Owner) { Handle(&Owner, RequestId, Lower, Payload, Socket, true); }))
        {
            return true;
        }
        PlaySweeteners(Self, RequestId, World, Payload, Prefix, Written.PeriodS, Socket);
        return true;
    }
    if (bAudit)
    {
        // What the graph holds is the spec, unless the request asks for something to hold it to.
        Spec.PeriodS = double(float(Written.PeriodS));
        Spec.RatePerMinute = 60.0 * FMath::Max(0.0, Written.Probability) / FMath::Max(1e-6, Spec.PeriodS); // a fed coin reads -1
        Spec.Weights = Written.Weights;
        Spec.NoRepeats = Written.NoRepeats;
        if (!McpSweetenerSteps::ReadSpec(Payload, false, Spec, Error, Code) || (Spec.Sounds.Num() == 0 && !McpSweetenerSteps::SoundsFromGraph(Written, Spec, Error, Code)) ||
            !McpSweeteners::StatsTicks(Hours, double(float(Written.PeriodS)), Ticks, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString(TEXT("The graph names no one-shot to audit.")) : Error, Code.IsEmpty() ? FString(TEXT("INVALID_ARGUMENT")) : Code);
            return true;
        }
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
    }
    // Proved from the core ticker and answered once the renders are in (McpSweetenerLatent.cpp): the game thread is not held.
    McpSweetenerSteps::AuditLater(Self, RequestId, Socket, TEXT("manage_audio ") + Lower, *Sound, MoveTemp(Spec), Written, Placed, Seconds, Hours, Resp);
    return true;
#else
    Self->SendAutomationError(Socket, RequestId, TEXT("Sweeteners are written and played with the MetaSound document builder of UE 5.5 or later."), TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
#endif
}
} // namespace

bool HandleSweetenerActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return Handle(Self, RequestId, Lower, Payload, Socket, false);
}
} // namespace McpAudioHandlers
