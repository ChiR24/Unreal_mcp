// Copyright (c) 2025 EngineWire Contributors
//
// arrange_by_relations' commit (McpArrangeJob.h), on the game thread: the scene checked unchanged since it was collected,
// then the plan made in one undo step (or only reported, on a dry run) and each relation judged as expect judges it.

#include "Domains/ControlActor/Relations/McpArrangeJob.h"

#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Relations/McpRelations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorMove.h"
#include "HAL/PlatformTime.h"
#include "ScopedTransaction.h"

namespace McpRelations
{
namespace
{
// Times the scene may change under a call before it is refused.
constexpr int32 MaxRedone = 2;

// timing: the seconds it took, the anneal's share, and the game thread's.
void TimingReply(FJsonObject& Result, const FArrangeJob& Job, double Committing)
{
    const auto Round = [](double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; };
    const TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>(), Game = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("solveSeconds"), Round(Job.SolvedAt - Job.Start));
    Timing->SetNumberField(TEXT("seconds"), Round(FPlatformTime::Seconds() - Job.Start));
    Timing->SetNumberField(TEXT("redone"), Job.Redone);
    Game->SetNumberField(TEXT("readMs"), Round(Job.ReadMs));
    Game->SetNumberField(TEXT("commitMs"), Round((FPlatformTime::Seconds() - Committing) * 1000.0));
    Timing->SetObjectField(TEXT("gameThread"), Game);
    Result.SetObjectField(TEXT("timing"), Timing);
}
} // namespace

void CommitArrange(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FArrangeJob, ESPMode::ThreadSafe>& Job)
{
    const double Committing = FPlatformTime::Seconds();
    // The scene changed while the plan was annealed: collect and anneal it again, or refuse at last.
    if (SceneOf(*Job, nullptr) != Job->Snapshot)
    {
        if (Job->Redone < MaxRedone)
        {
            const TSharedRef<FArrangeJob, ESPMode::ThreadSafe> Again = MakeShared<FArrangeJob, ESPMode::ThreadSafe>();
            Again->Texts = Job->Texts;
            Again->Asked = Job->Asked;
            Again->Involved = Job->Involved;
            Again->Movers = Job->Movers;
            Again->Skipped = Job->Skipped;
            Again->bDryRun = Job->bDryRun;
            Again->Seed = Job->Seed;
            Again->Start = Job->Start;
            Again->ReadMs = Job->ReadMs;
            Again->Redone = Job->Redone + 1;
            StartArrange(Bridge, RequestId, Socket, Again);
            return;
        }
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The actors to arrange, or the scene around them, changed while the plan was made, %d times running: call again once the level is still."), Job->Redone + 1),
                                   TEXT("CONFLICT"));
        return;
    }
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const TArray<FArrangeAsked>& Asked = Job->Asked;
    const TArray<McpArrange::FBody>& Bodies = Job->Bodies;
    const TArray<McpArrange::FGoal>& Goals = Job->Goals;
    const TArray<TSharedPtr<FJsonValue>>& Skipped = Job->Skipped;
    const McpArrange::FSolve& Solve = Job->Solve;
    const bool bDryRun = Job->bDryRun;
    TArray<TSharedPtr<FJsonValue>> Moved;
    TArray<UObject*> Changed;
    {
        const FScopedTransaction Transaction(NSLOCTEXT("McpRelations", "ArrangeByRelations", "Arrange By Relations"), !bDryRun);
        for (const McpArrange::FBody& Body : Bodies)
        {
            const double Turn = FMath::RadiansToDegrees(FMath::FindDeltaAngleRadians(Body.SeedYaw, Body.Yaw));
            if (!Body.bMover || (FVector::Dist(Body.Location, Body.Seed) < 0.5 && FMath::Abs(Turn) < 0.5))
            {
                continue;
            }
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("actorName"), McpActorRef(Body.Actor));
            Row->SetArrayField(TEXT("from"), McpHandlerUtils::VectorToJsonArray(Body.Seed));
            Row->SetArrayField(TEXT("to"), McpHandlerUtils::VectorToJsonArray(Body.Location));
            Row->SetNumberField(TEXT("turned"), FMath::RoundToDouble(Turn));
            Moved.Add(MakeShared<FJsonValueObject>(Row));
            if (!bDryRun)
            {
                Changed.Add(Body.Actor);
                FRotator Rotation = Body.Actor->GetActorRotation();
                Rotation.Yaw = FMath::RadiansToDegrees(Body.Yaw);
                Body.Actor->Modify();
                Body.Actor->SetActorLocationAndRotation(Body.Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
                McpFinishEditorMove(Body.Actor);
                Body.Actor->MarkPackageDirty();
            }
        }
    }
    TArray<TSharedPtr<FJsonValue>> Judged;
    int32 Unmet = 0;
    for (int32 Index = 0; Index < Asked.Num(); ++Index)
    {
        FString Actual;
        TSharedPtr<FJsonObject> NextCall;
        const double Miss = McpArrange::Miss(Bodies, Goals[Index], false);
        const bool bHolds = bDryRun ? Miss < 1e-4
            : JudgePair(World, Asked[Index].Subject, Asked[Index].Kind, Asked[Index].Object, Asked[Index].Within, Actual, NextCall);
        Unmet += bHolds ? 0 : 1;
        if (bDryRun)
        {
            Actual = bHolds ? FString(TEXT("the plan meets it")) : FString::Printf(TEXT("the plan misses it by about %.0f cm"), 100.0 * FMath::Sqrt(Miss));
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("relation"), Asked[Index].Text);
        Row->SetStringField(TEXT("verdict"), bHolds ? TEXT("ok") : TEXT("failed"));
        Row->SetStringField(TEXT("actual"), Actual);
        Judged.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("moved"), Moved);
    Result->SetArrayField(TEXT("relations"), Judged);
    Result->SetNumberField(TEXT("unmet"), Unmet);
    Result->SetNumberField(TEXT("steps"), Solve.Steps);
    TimingReply(*Result, *Job, Committing);
    if (Job->InScope > Job->Considered)
    {
        // Only the nearest were kept clear of: the rest stood within reach but were not looked at.
        Result->SetBoolField(TEXT("sceneTruncated"), true);
        Result->SetNumberField(TEXT("sceneInReach"), Job->InScope);
        Result->SetNumberField(TEXT("sceneConsidered"), Job->Considered);
    }
    if (Skipped.Num() > 0)
    {
        Result->SetArrayField(TEXT("skipped"), Skipped);
    }
    if (bDryRun)
    {
        Result->SetBoolField(TEXT("dryRun"), true);
    }
    else
    {
        McpSetAffectedActors(Result, Changed);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d actor(s): %d of %d relations %s."),
        bDryRun ? TEXT("Would move") : TEXT("Moved"), Moved.Num(), Asked.Num() - Unmet, Asked.Num(),
        bDryRun ? TEXT("met by the plan") : TEXT("hold")), Result, FString());
}
} // namespace McpRelations
