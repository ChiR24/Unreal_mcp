// Copyright (c) 2025 EngineWire Contributors

// compile_soundscape and audit_soundscape: a level's ambience placed by a 0-1 program over listeners standing on its
// floors (McpSoundscape), each layer held to its band of levels in its zone and under its quiet level elsewhere,
// under a voice budget, as the engine hears it; written as Ambient Sound actors, then heard again from the actors
// themselves. A compile's program is solved on a worker, so the game thread is not held for its seconds, and the call
// answers once it is in, in its request's brackets (McpAudioLatentReply): the level, its current level and the layers'
// sounds are held to what the survey read before anything is written.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "Engine/Level.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "UObject/StrongObjectPtr.h"

namespace McpAudioHandlers
{
namespace
{
// A compile under way: what the survey read and planned on the game thread, solved on a worker, then written.
struct FSoundscapeRun
{
    TWeakObjectPtr<UEngineWireSubsystem> Self;
    FString RequestId;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    TSharedPtr<FJsonObject> Payload, Resp;
    McpSoundscape::FOptions Options;
    TArray<TStrongObjectPtr<USoundBase>> Sounds; // the layers' sounds, held while the program is solved
    TArray<FString> SoundPaths;
    McpSoundscape::FSite Site;
    TSharedPtr<McpSoundscape::FPlanned, ESPMode::ThreadSafe> Planned;
    McpSoundscape::FPlacement Placement;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ULevel> Level; // its current level when the call came, where the emitters are spawned
    bool bSolved = false;
    FString Error, Code;
};

// The soundscape's emitters as the engine plays them, heard at every listener and judged (a compile's against what its
// program predicted), and the reply.
void Prove(UEngineWireSubsystem& Self, UWorld* World, bool bCompile, const McpSoundscape::FOptions& Options, const McpSoundscape::FSite& Site,
           const McpSoundscape::FPlacement& Placement, const TSharedPtr<FJsonObject>& Resp, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId)
{
    TArray<FString> Notes;
    const TArray<McpSoundscape::FVoice> Voices = McpSoundscape::ReadVoices(World, Options, Notes);
    // An audit hears every tagged emitter at every listener (a trace and the Audio Volumes' lookup each); a compile's are
    // its own placement, within the candidates' bound.
    if (!bCompile && int64(Voices.Num()) * Site.Listeners.Num() > McpSoundscape::MaxPairs) // mcp-cap: input the call is refused before any is heard
    {
        Self.SendAutomationError(Socket, RequestId,
                                 FString::Printf(TEXT("%d emitters at %d listeners are more pairs than %lld: give a larger listenerSpacing or a smaller region."), Voices.Num(),
                                                 Site.Listeners.Num(), static_cast<int64>(McpSoundscape::MaxPairs)),
                                 TEXT("INVALID_ARGUMENT"));
        return;
    }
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
    Self.SendAutomationResponse(Socket, RequestId, true, Message, Resp);
}

// The compile once its program is solved: in the level it was asked of, with the layers' sounds the survey read, the
// layers' assets written and the emitters placed, then proven. A refusal before the write changes nothing.
void Write(UEngineWireSubsystem& Self, FSoundscapeRun& Run)
{
    UWorld* World = McpAudioOwnLevelOrReply(&Self, Run.Socket, Run.RequestId);
    if (!World)
    {
        return;
    }
    if (World != Run.World.Get() || !Run.Level.IsValid() || World->GetCurrentLevel() != Run.Level.Get())
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, TEXT("The editor level, or its current level, changed while CP-SAT solved. Nothing was changed."), TEXT("NO_WORLD"));
        return;
    }
    for (int32 L = 0; L < Run.Sounds.Num(); ++L)
    {
        const USoundBase* Now = FindObject<USoundBase>(nullptr, *Run.SoundPaths[L]);
        if (!IsValid(Now) || Now != Run.Sounds[L].Get())
        {
            Self.SendAutomationError(Run.Socket, Run.RequestId, FString::Printf(TEXT("%s (layer %s) was deleted or reloaded while CP-SAT solved. Nothing was changed."), *Run.SoundPaths[L],
                                                                                *Run.Options.Layers[L].Name),
                                     TEXT("ASSET_NOT_FOUND"));
            return;
        }
    }
    if (!Run.bSolved)
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Run.Error, Run.Code);
        return;
    }
    FString Error, Code;
    // A placement of no emitter would only take the earlier soundscape away: refused before anything is written.
    if (Run.Placement.Voices.Num() == 0)
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId,
                                 FString::Printf(TEXT("CP-SAT placed no emitter (%s): no candidate spot at any of the layers' volumes brings a listener into its band. Give louder volumes or a lower band. Nothing was changed."),
                                                 *Run.Placement.Phases),
                                 TEXT("NO_PLACEMENT"));
        return;
    }
    // By default under the open map's own folder, so two maps' soundscapes of one prefix keep their own assets.
    FString Folder = TEXT("/Game/Audio/Soundscape/") + McpSoundscape::MapFolder(*World);
    Run.Payload->TryGetStringField(TEXT("folder"), Folder);
    Folder = Folder / Run.Options.Prefix;
    // The emitters a rerun replaces must be the caller's to remove, and the layers' assets are written and saved
    // before the level changes; the new emitters are placed before the old ones go, so a failure keeps the old,
    // playing through the assets as they were (FLayerAssets::PutBack).
    TArray<AActor*> Old;
    if (!McpAcousticPlace::OwnTagged(World, AAmbientSound::StaticClass(), McpSoundscape::SceneTag(Run.Options.Prefix), Old, Error))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
        return;
    }
    McpSoundscape::FLayerAssets Layers(McpAudioOutputs::OwnerOf(McpSoundscape::SceneTag(Run.Options.Prefix).ToString(), *World));
    TArray<TSharedPtr<FJsonValue>> Assets, Placed;
    if (!Layers.Write(*World, Run.Options, Folder, Assets, Error, Code))
    {
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error, Code);
        return;
    }
    bool bPlaced = false;
    FString Level;
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Soundscape")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        McpAcousticPlace::FReplacement Replacement(World, Old);
        bPlaced = McpSoundscape::Emit(World, Run.Options, Run.Placement, Layers.Attenuations, Layers.Classes, Replacement, Placed, Error);
        if (bPlaced)
        {
            Layers.Keep();
            Replacement.Commit(Run.Resp);
            McpAcousticPlace::DescribeUndo(Transaction, Layers.Saved(), Run.Resp); // the step holds the emitters; the layers saved before it stay
        }
        else
        {
            Level = Replacement.Discard(TEXT("emitters"));
        }
    }
    if (!bPlaced)
    {
        // The new emitters go first; the assets they would have played are put back after them.
        Self.SendAutomationError(Run.Socket, Run.RequestId, Error + Layers.PutBack() + Level, TEXT("SPAWN_FAILED"));
        return;
    }
    Run.Resp->SetArrayField(TEXT("emitters"), Placed);
    Run.Resp->SetArrayField(TEXT("assets"), Assets);
    TSharedPtr<FJsonObject> Solver = MakeShared<FJsonObject>();
    Solver->SetStringField(TEXT("status"), Run.Placement.Status);
    Solver->SetStringField(TEXT("phases"), Run.Placement.Phases);
    Solver->SetNumberField(TEXT("objective"), Run.Placement.Objective);
    Solver->SetNumberField(TEXT("bound"), Run.Placement.Bound);
    Solver->SetNumberField(TEXT("seconds"), Run.Placement.WallSeconds);
    Solver->SetNumberField(TEXT("candidates"), Run.Placement.Candidates);
    Solver->SetNumberField(TEXT("variables"), Run.Placement.Variables);
    Solver->SetNumberField(TEXT("constraints"), Run.Placement.Constraints);
    Run.Resp->SetObjectField(TEXT("solver"), Solver);
    Prove(Self, World, true, Run.Options, Run.Site, Run.Placement, Run.Resp, Run.Socket, Run.RequestId);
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
    UWorld* World = McpAudioOwnLevelOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    McpSoundscape::FOptions Options;
    FString Error, Code = TEXT("INVALID_ARGUMENT");
    if (!McpSoundscape::ReadOptions(Payload, Options, Error, Code))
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
    if (!bCompile)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
        Prove(*Self, World, false, Options, Site, McpSoundscape::FPlacement(), Resp, Socket, RequestId);
        return true;
    }
    const TSharedRef<FSoundscapeRun> Run = MakeShared<FSoundscapeRun>();
    if (!McpSoundscape::Plan(World, Options, Site, Run->Planned, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    Run->Self = Self;
    Run->RequestId = RequestId;
    Run->Socket = Socket;
    Run->Payload = Payload;
    Run->Resp = Resp;
    Run->World = World;
    Run->Level = World->GetCurrentLevel();
    for (const McpSoundscape::FLayer& Layer : Options.Layers)
    {
        Run->Sounds.Emplace(Layer.Sound);
        Run->SoundPaths.Add(Layer.Sound->GetPathName());
    }
    Run->Options = MoveTemp(Options);
    Run->Site = MoveTemp(Site);
    // The program reads only numbers (McpSoundscape::Solve): solved on a worker, then written in the request's brackets;
    // the run and its holds on the layers' sounds are let go on the game thread.
    McpAudioOnWorkerThenGame(Run, [](FSoundscapeRun& R) { R.bSolved = McpSoundscape::Solve(R.Options, R.Site, *R.Planned, R.Placement, R.Error, R.Code); },
                             [](const TSharedRef<FSoundscapeRun>& R)
                             { McpAudioLatentReply(R->Self, R->RequestId, TEXT("manage_audio compile_soundscape"), [R](UEngineWireSubsystem& Owner) { Write(Owner, *R); }); });
    return true;
}
} // namespace McpAudioHandlers
