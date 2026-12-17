// Copyright (c) 2025 EngineWire Contributors
// compile_coverage's report (McpCoverageReport.h): the plan as shots and cuts, with the solver's evidence beside it.
#include "Domains/Sequence/Coverage/McpCoverageReport.h"

#include "Domains/Sequence/Coverage/McpCoverage.h"
#include "Domains/Sequence/Coverage/McpCoverageScene.h"
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"

namespace McpCoverage::CoverageReport
{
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
} // namespace McpCoverage::CoverageReport
