// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence compile_coverage (McpCoverage.h): the beats read, setups placed and judged against every beat, the
// continuity of every possible cut judged by the sequence rule set, the set cover solved by CP-SAT, the cameras and
// cuts written as one undo step and proved.
#include "Domains/Sequence/Coverage/McpCoverage.h"

#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Coverage/McpCoverageScene.h"
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"

namespace McpCoverage
{
namespace CoverageHandler
{
constexpr int32 MaxSubjects = 4;
constexpr int32 MaxBeats = 64;

// The beats, in order, within the playback range; their subjects among the scene's (all of them when not named).
FString ReadBeats(const TSharedPtr<FJsonObject>& Payload, const ULevelSequence& Sequence, const TArray<AActor*>& Subjects,
                  TFunctionRef<AActor*(const FString&)> Find, TArray<FBeat>& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Payload->TryGetArrayField(TEXT("beats"), Rows) || Rows->Num() < 1 || Rows->Num() > MaxBeats)
    {
        return FString::Printf(TEXT("beats lists 1 to %d beats, each {start, end} in seconds from the playback start."), MaxBeats);
    }
    const UMovieScene* Scene = Sequence.GetMovieScene();
    const FFrameRate Ticks = Scene->GetTickResolution();
    const TRange<FFrameNumber> Range = Scene->GetPlaybackRange();
    const FFrameNumber From = Range.GetLowerBoundValue(), To = Range.GetUpperBoundValue();
    for (int32 I = 0; I < Rows->Num(); ++I)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        double Start = 0, End = 0;
        if (!(*Rows)[I]->TryGetObject(Row) || !(*Row)->TryGetNumberField(TEXT("start"), Start) || !(*Row)->TryGetNumberField(TEXT("end"), End) || End <= Start)
        {
            return FString::Printf(TEXT("beats[%d]: {start, end} in seconds, end after start."), I);
        }
        FBeat& Beat = Out.AddDefaulted_GetRef();
        Beat.Start = From + Ticks.AsFrameNumber(Start);
        Beat.End = From + Ticks.AsFrameNumber(End);
        if (Beat.Start < From || Beat.End > To || (I > 0 && Beat.Start < Out[I - 1].End))
        {
            return FString::Printf(TEXT("beats[%d]: inside the playback range (%.2f s long), after the beat before."), I, Ticks.AsSeconds(To - From));
        }
        for (const FString& Name : McpHandlerUtils::GetStringArrayField(*Row, TEXT("subjects")))
        {
            const int32 S = Subjects.IndexOfByKey(Find(Name));
            if (S == INDEX_NONE)
            {
                return FString::Printf(TEXT("beats[%d]: '%s' is not one of subjects."), I, *Name);
            }
            Beat.Subjects.AddUnique(S);
        }
        if (Beat.Subjects.IsEmpty())
        {
            for (int32 S = 0; S < Subjects.Num(); ++S)
            {
                Beat.Subjects.Add(S);
            }
        }
        FString Size;
        if ((*Row)->TryGetStringField(TEXT("size"), Size))
        {
            for (int32 Z = 0; Z < 3; ++Z)
            {
                Beat.Size = Size.Equals(ShotSizeName[Z], ESearchCase::IgnoreCase) ? Z : Beat.Size;
            }
            if (Beat.Size == INDEX_NONE)
            {
                return FString::Printf(TEXT("beats[%d]: size is close, medium or wide."), I);
            }
        }
    }
    return FString();
}

TSharedPtr<FJsonObject> DescribePlan(const FScene& Scene, const TArray<FBeat>& Beats, const TArray<FSetup>& Setups, const TArray<FRun>& Runs,
                                     const FCoverPlan& Plan, const TMap<int32, AActor*>& Cameras, const FFrameRate& Display)
{
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    const auto Frame = [&](FFrameNumber At) { return FFrameRate::TransformTime(FFrameTime(At), Scene.Ticks, Display).RoundToFrame().Value; };
    TArray<TSharedPtr<FJsonValue>> Shots;
    for (const FRun& Run : Runs)
    {
        const FSetup& S = Setups[Run.Setup];
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("camera"), Cameras.Contains(Run.Setup) ? Cameras[Run.Setup]->GetActorLabel() : FString::Printf(TEXT("setup %d"), Plan.Used.IndexOfByKey(Run.Setup) + 1));
        Row->SetStringField(TEXT("grammar"), S.Grammar);
        if (S.Size != INDEX_NONE)
        {
            Row->SetStringField(TEXT("size"), ShotSizeName[S.Size]);
        }
        TArray<FString> Framed;
        for (const int32 F : S.Framed)
        {
            Framed.Add(Scene.Subjects[F]->GetActorLabel());
        }
        Row->SetArrayField(TEXT("framed"), McpHandlerUtils::ToJsonStringArray(Framed));
        Row->SetNumberField(TEXT("firstBeat"), Run.First);
        Row->SetNumberField(TEXT("lastBeat"), Run.Last);
        Row->SetNumberField(TEXT("startFrame"), Frame(Run.Start));
        Row->SetNumberField(TEXT("endFrame"), Frame(Run.End));
        Row->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(S.Camera.GetLocation()));
        Row->SetNumberField(TEXT("focalLength"), S.FocalLength);
        Shots.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("shots"), Shots);
    Result->SetNumberField(TEXT("cuts"), FMath::Max(Runs.Num() - 1, 0));
    Result->SetNumberField(TEXT("setupsUsed"), Plan.Used.Num());
    Result->SetNumberField(TEXT("setupsConsidered"), Setups.Num());
    Result->SetNumberField(TEXT("side"), Plan.Side);
    const TSharedPtr<FJsonObject> Solver = MakeShared<FJsonObject>();
    Solver->SetStringField(TEXT("status"), Plan.bOptimal ? TEXT("optimal") : TEXT("feasible"));
    Solver->SetNumberField(TEXT("objective"), Plan.Objective);
    Solver->SetNumberField(TEXT("variables"), Plan.Variables);
    Solver->SetNumberField(TEXT("constraints"), Plan.Constraints);
    Solver->SetNumberField(TEXT("forbiddenCuts"), Plan.ForbiddenCuts);
    Solver->SetNumberField(TEXT("seconds"), Plan.Seconds);
    Result->SetObjectField(TEXT("solver"), Solver);
    return Result;
}
} // namespace CoverageHandler

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    using namespace CoverageHandler;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Needs the editor world with Play In Editor stopped."), TEXT("NO_WORLD"));
        return true;
    }
    ULevelSequence* Sequence = McpSequenceCinematics::LoadSequenceOrSend(Bridge, Socket, RequestId, Payload);
    if (!Sequence)
    {
        return true;
    }
    TArray<AActor*> Subjects;
    TArray<FString> Missing;
    const TArray<FString> Names = McpHandlerUtils::GetStringArrayField(Payload, TEXT("subjects"));
    for (const FString& Name : Names)
    {
        AActor* Actor = Find(Name);
        Actor ? (void)Subjects.AddUnique(Actor) : (void)Missing.Add(Name);
    }
    if (Missing.Num() > 0)
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
        SendStandardErrorResponse(&Bridge, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"),
                                  FString::Printf(TEXT("No actor is named %s; nothing changed."), *FString::Join(Missing, TEXT(", "))), Details);
        return true;
    }
    TArray<FBeat> Beats;
    FString Error = Subjects.Num() < 1 || Subjects.Num() > MaxSubjects || Subjects.Num() != Names.Num()
                        ? FString::Printf(TEXT("subjects names 1 to %d different actors, the main one first."), MaxSubjects)
                        : ReadBeats(Payload, *Sequence, Subjects, Find, Beats);
    FString Prefix = TEXT("Coverage");
    Payload->TryGetStringField(TEXT("cameraPrefix"), Prefix);
    FCoverModel Model;
    Payload->TryGetNumberField(TEXT("setupCost"), Model.SetupCost);
    Error = Error.IsEmpty() && (Model.SetupCost < 0 || Model.SetupCost > 100) ? TEXT("setupCost: 0 to 100.") : Error;
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FScene Scene;
    BuildScene(*World, *Sequence, Subjects, Scene);
    const TArray<FSetup> Setups = MakeSetups(Scene, Beats);
    Model.Beats = Beats.Num();
    Model.Setups = Setups.Num();
    TArray<TArray<int32>> ByBeat;
    ByBeat.SetNum(Beats.Num());
    for (int32 B = 0; B < Beats.Num(); ++B)
    {
        for (int32 K = 0; K < Setups.Num(); ++K)
        {
            FCover Cover;
            if (CoverOf(Scene, Setups[K], B, Beats[B], Cover))
            {
                Cover.Setup = K;
                Model.Covers.Add(Cover);
                ByBeat[B].Add(K);
            }
        }
    }
    // Every cut the edit could make, judged in one run of the continuity rules.
    TArray<McpSeqAudit::FCutView> Views;
    TArray<FIntVector> Keys; // (beat, from, to)
    for (int32 B = 0; B + 1 < Beats.Num(); ++B)
    {
        for (const int32 K : ByBeat[B])
        {
            for (const int32 L : ByBeat[B + 1])
            {
                if (K != L)
                {
                    Views.Add(CutView(Scene, Setups[K].Camera, Setups[K].HorizontalFov(), Setups[L].Camera, Setups[L].HorizontalFov(), Beats[B + 1].Start));
                    Keys.Add(FIntVector(B, K, L));
                }
            }
        }
    }
    FString RuleError;
    const TArray<McpSeqAudit::FCutJudgement> Judged = McpSeqAudit::JudgeCuts(Views, &RuleError);
    if (!RuleError.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The continuity rules did not load: %s"), *RuleError), TEXT("RULES_UNAVAILABLE"));
        return true;
    }
    TSet<FIntVector> Forbidden;
    for (int32 I = 0; I < Judged.Num(); ++I)
    {
        if (Judged[I].bJump || Judged[I].bCrossed || Judged[I].bDirectionFlipped)
        {
            Forbidden.Add(Keys[I]);
        }
    }
    Model.CutAllowed = [&Forbidden](int32 B, int32 From, int32 To) { return !Forbidden.Contains(FIntVector(B, From, To)); };
    FCoverPlan Plan;
    FString Code;
    if (!SolveCover(Model, Plan, Code, Error))
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        TArray<TSharedPtr<FJsonValue>> Uncovered;
        for (const int32 B : Plan.Uncovered)
        {
            Uncovered.Add(MakeShared<FJsonValueNumber>(B));
        }
        Details->SetArrayField(TEXT("uncoveredBeats"), Uncovered);
        Details->SetNumberField(TEXT("setupsConsidered"), Setups.Num());
        SendStandardErrorResponse(&Bridge, Socket, RequestId, Code, FString::Printf(TEXT("No coverage: %s; nothing changed."), *Error), Details);
        return true;
    }
    const TArray<FRun> Runs = RunsOf(Beats, Plan);
    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dryRun"), bDryRun);
    TMap<int32, AActor*> Cameras;
    const FFrameRate Display = Sequence->GetMovieScene()->GetDisplayRate();
    TSharedPtr<FJsonObject> Written = McpHandlerUtils::CreateResultObject();
    if (!bDryRun && !WriteCoverage(*Sequence, Setups, Runs, Plan, Prefix, Cameras, Written, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    const TSharedPtr<FJsonObject> Result = DescribePlan(Scene, Beats, Setups, Runs, Plan, Cameras, Display);
    if (Written->HasField(TEXT("undo")))
    {
        Result->SetField(TEXT("undo"), Written->TryGetField(TEXT("undo")));
    }
    Result->SetStringField(TEXT("sequencePath"), Sequence->GetOutermost()->GetName());
    Result->SetBoolField(TEXT("dryRun"), bDryRun);
    const bool bPass = Prove(Scene, Beats, Setups, Runs, bDryRun ? nullptr : &Cameras, Display, Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("%s %d beat(s) with %d setup(s) of %d placed, %d cut(s); proof %s."), bDryRun ? TEXT("Would cover") : TEXT("Covered"),
                                                  Beats.Num(), Plan.Used.Num(), Setups.Num(), FMath::Max(Runs.Num() - 1, 0), bPass ? TEXT("pass") : TEXT("fail")),
                                  Result);
    return true;
}
} // namespace McpCoverage
