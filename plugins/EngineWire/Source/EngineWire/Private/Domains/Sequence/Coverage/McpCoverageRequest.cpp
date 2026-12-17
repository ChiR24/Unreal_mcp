// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage's request and reply (McpCoverageWrite.h): the beats read and checked against the playback range, and
// the plan described shot by shot with the solver's figures.
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"

#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"

namespace McpCoverage
{
namespace CoverageHandler
{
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
    const FFrameRate Ticks = Scene->GetTickResolution(), Display = Scene->GetDisplayRate();
    const TRange<FFrameNumber> Range = Scene->GetPlaybackRange();
    const FFrameNumber From = Range.GetLowerBoundValue(), To = Range.GetUpperBoundValue();
    const double Length = Ticks.AsSeconds(To - From);
    for (int32 I = 0; I < Rows->Num(); ++I)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        double Start = 0, End = 0;
        if (!(*Rows)[I]->TryGetObject(Row) || !(*Row)->TryGetNumberField(TEXT("start"), Start) || !(*Row)->TryGetNumberField(TEXT("end"), End) || End <= Start)
        {
            return FString::Printf(TEXT("beats[%d]: {start, end} in seconds, end after start."), I);
        }
        // Held to the range in seconds before they become ticks: a time past what a frame number holds has no tick.
        if (Start < 0.0 || End > Length)
        {
            return FString::Printf(TEXT("beats[%d]: inside the playback range (%.2f s long), after the beat before."), I, Length);
        }
        FBeat& Beat = Out.AddDefaulted_GetRef();
        Beat.Start = From + Ticks.AsFrameNumber(Start);
        Beat.End = From + Ticks.AsFrameNumber(End);
        if (Beat.End > To || (I > 0 && Beat.Start < Out[I - 1].End))
        {
            return FString::Printf(TEXT("beats[%d]: inside the playback range (%.2f s long), after the beat before."), I, Length);
        }
        // A beat shorter than a frame plays no frame of its own: no shot could be cut to it.
        if (McpAutoEdit::ShownFrom(Beat.Start, Ticks, Display) >= McpAutoEdit::ShownFrom(Beat.End, Ticks, Display))
        {
            return FString::Printf(TEXT("beats[%d]: %.4f to %.4f s plays no frame at the sequence's %.2f fps: give it at least one."), I, Start, End,
                                   Display.AsDecimal());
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
    const auto Frame = [&](FFrameNumber At) { return McpAutoEdit::ShownFrom(At, Scene.Ticks, Display); }; // a shot's first frame, and the next's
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
} // namespace McpCoverage
