// Copyright (c) 2025 EngineWire Contributors

// compile_soundscape and audit_soundscape: a level's ambience placed by a 0-1 program over listeners standing on its
// floors (McpSoundscape), each layer held to its band of levels in its zone and under its quiet level elsewhere,
// under a voice budget, as the engine hears it; written as Ambient Sound actors, then heard again from the actors
// themselves.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "Foundation/McpScopedEditorTransaction.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundClass.h"

namespace McpAudioHandlers
{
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
        // A placement of no emitter would only take the earlier soundscape away: refused before anything is written.
        if (Placement.Voices.Num() == 0)
        {
            Self->SendAutomationError(Socket, RequestId,
                                      FString::Printf(TEXT("CP-SAT placed no emitter (%s): no candidate spot at any of the layers' volumes brings a listener into its band. Give louder volumes or a lower band. Nothing was changed."),
                                                      *Placement.Phases),
                                      TEXT("NO_PLACEMENT"));
            return true;
        }
        // By default under the open map's own folder, so two maps' soundscapes of one prefix keep their own assets.
        FString Folder = TEXT("/Game/Audio/Soundscape/") + McpSoundscape::MapFolder(*World);
        Payload->TryGetStringField(TEXT("folder"), Folder);
        Folder = Folder / Options.Prefix;
        // The emitters a rerun replaces must be the caller's to remove, and the layers' assets are written and saved
        // before the level changes; the new emitters are placed before the old ones go, so a failure keeps the old,
        // playing through the assets as they were (FLayerAssets::PutBack).
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAmbientSound::StaticClass(), McpSoundscape::SceneTag(Options.Prefix), Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        McpSoundscape::FLayerAssets Layers(McpAudioOutputs::OwnerOf(McpSoundscape::SceneTag(Options.Prefix).ToString(), *World));
        TArray<TSharedPtr<FJsonValue>> Assets, Placed;
        if (!Layers.Write(*World, Options, Folder, Assets, Error, Code))
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code);
            return true;
        }
        bool bPlaced = false;
        FString Level;
        {
            FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Soundscape")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
            McpAcousticPlace::FReplacement Replacement(World, Old);
            bPlaced = McpSoundscape::Emit(World, Options, Placement, Layers.Attenuations, Layers.Classes, Replacement, Placed, Error);
            if (bPlaced)
            {
                Layers.Keep();
                Replacement.Commit(Resp);
                McpAcousticPlace::DescribeUndo(Transaction, Layers.Saved(), Resp); // the step holds the emitters; the layers saved before it stay
            }
            else
            {
                Level = Replacement.Discard(TEXT("emitters"));
            }
        }
        if (!bPlaced)
        {
            // The new emitters go first; the assets they would have played are put back after them.
            Self->SendAutomationError(Socket, RequestId, Error + Layers.PutBack() + Level, TEXT("SPAWN_FAILED"));
            return true;
        }
        Resp->SetArrayField(TEXT("emitters"), Placed);
        Resp->SetArrayField(TEXT("assets"), Assets);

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
    const TArray<McpSoundscape::FVoice> Voices = McpSoundscape::ReadVoices(World, Options, Notes);
    // An audit hears every tagged emitter at every listener (a trace and the Audio Volumes' lookup each); a compile's are
    // its own placement, within the candidates' bound.
    if (!bCompile && int64(Voices.Num()) * Site.Listeners.Num() > McpSoundscape::MaxPairs) // mcp-cap: input the call is refused before any is heard
    {
        Self->SendAutomationError(Socket, RequestId,
                                  FString::Printf(TEXT("%d emitters at %d listeners are more pairs than %lld: give a larger listenerSpacing or a smaller region."), Voices.Num(),
                                                  Site.Listeners.Num(), static_cast<int64>(McpSoundscape::MaxPairs)),
                                  TEXT("INVALID_ARGUMENT"));
        return true;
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
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
}
} // namespace McpAudioHandlers
