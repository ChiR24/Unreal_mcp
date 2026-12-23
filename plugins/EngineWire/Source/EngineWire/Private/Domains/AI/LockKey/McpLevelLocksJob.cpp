// Copyright (c) 2025 EngineWire Contributors
//
// verify_lock_and_key off the game thread (McpAnytime.h): the pawn, the locks, keys and goals are read on the game
// thread (ReadVerify); the movement graph's traces and the search run on a worker (SolveVerify) under a watch on the area
// the graph may take (McpWorldWatch.h); the answer is sent back on the game thread, or computed again when the area
// changed meanwhile, at most twice.

#include "Domains/AI/LockKey/McpLevelLocks.h"

#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "Foundation/Solvers/Anytime/McpWorldWatch.h"
#include "HAL/PlatformTime.h"
#include "UObject/StrongObjectPtr.h"

namespace McpLevelLocks
{
namespace
{
// Times the area may change under a call before it is refused.
constexpr int32 MaxRedone = 2;

struct FVerifyJob
{
    McpAnytime::FCall Call;
    TSharedPtr<FJsonObject> Payload;
    UWorld* World = nullptr; // used only inside the watch's uses
    FVerifyRead Read;
    double Began = 0.0, SolvedAt = 0.0;
    /** Made and released on the game thread only. */
    TUniquePtr<McpAnytime::FWorldWatch> Watch;
    TUniquePtr<TArray<TStrongObjectPtr<UObject>>> Keep;
    McpAnytime::FMeter Meter;
    FVerified Out;
    TFunction<void(FVerified&)> Done;
};

void Commit(FVerifyJob& Job)
{
    const double Committing = FPlatformTime::Seconds();
    FVerified& Out = Job.Out;
    if (Job.Watch->Changed())
    {
        if (Out.Redone < MaxRedone && !Job.Watch->Gone())
        {
            VerifyLater(Job.Call, Job.Payload, MoveTemp(Job.Done), Out.Redone + 1);
            return;
        }
        Out.bOk = false;
        Out.Code = TEXT("CONFLICT");
        Out.Message = Job.Watch->Gone() ? FString(TEXT("The level was closed while it was checked."))
            : FString::Printf(TEXT("The level changed in the area checked while it was checked, %d times running: call again once the level is still."), Out.Redone + 1);
    }
    const auto Round = [](double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; };
    const TSharedPtr<FJsonObject> Game = MakeShared<FJsonObject>();
    Out.Timing = MakeShared<FJsonObject>();
    Out.Timing->SetNumberField(TEXT("solveSeconds"), Round(Job.SolvedAt - Job.Began));
    Out.Timing->SetNumberField(TEXT("seconds"), Round(FPlatformTime::Seconds() - Job.Began));
    Out.Timing->SetNumberField(TEXT("redone"), Out.Redone);
    Game->SetNumberField(TEXT("readMs"), Round(Out.ReadMs));
    Game->SetNumberField(TEXT("commitMs"), Round((FPlatformTime::Seconds() - Committing) * 1000.0));
    Out.Timing->SetObjectField(TEXT("gameThread"), Game);
    if (Out.bOk) Out.Result->SetObjectField(TEXT("timing"), Out.Timing);
    Job.Done(Out);
}
} // namespace

void VerifyLater(const McpAnytime::FCall& Call, const TSharedPtr<FJsonObject>& Payload, TFunction<void(FVerified&)> Done, int32 Redone)
{
    const TSharedRef<FVerifyJob, ESPMode::ThreadSafe> Job = MakeShared<FVerifyJob, ESPMode::ThreadSafe>();
    Job->Began = FPlatformTime::Seconds();
    Job->Out.Redone = Redone;
    Job->Done = MoveTemp(Done);
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || !ReadVerify(World, Payload, Job->Read, Job->Out.Message, Job->Out.Code))
    {
        if (!World)
        {
            Job->Out.Message = TEXT("No editor level is open.");
            Job->Out.Code = TEXT("NO_WORLD");
        }
        // Answered later like every other: who built what is checked has kept what its own bracket says of it (McpLateReply.h).
        McpAnytime::Launch(Job->Meter, Call, []() {}, [Job]() { Job->Done(Job->Out); });
        return;
    }
    Job->Call = Call;
    Job->Payload = Payload;
    Job->World = World;
    // What the worker names, held from collection: placed pawns, and the locks, keys and goals.
    Job->Keep = MakeUnique<TArray<TStrongObjectPtr<UObject>>>();
    const auto Hold = [&Job](const AActor* Actor) { Job->Keep->Emplace(const_cast<AActor*>(Actor)); };
    for (const AActor* Actor : Job->Read.Ignore) Hold(Actor);
    for (const FLockSpec& Lock : Job->Read.Spec.Locks) Hold(Lock.Actor);
    for (const FGoalSpec& Goal : Job->Read.Spec.Goals) Hold(Goal.Actor);
    // The widest area the graph may take (three widenings), watched while it is built and searched.
    Job->Watch = MakeUnique<McpAnytime::FWorldWatch>(World, McpReach::Widen(Job->Read.Bounds, 7.0 * Job->Read.Margin));
    Job->Out.ReadMs = (FPlatformTime::Seconds() - Job->Began) * 1000.0;
    McpAnytime::Launch(
        Job->Meter, Call,
        [Job]() {
            Job->Out.bOk = SolveVerify(Job->World, Job->Read, Job->Began, Job->Out.Result, Job->Out.Message, Job->Out.Code, Job->Watch.Get());
            Job->SolvedAt = FPlatformTime::Seconds();
        },
        [Job]() {
            Commit(*Job);
            Job->Watch.Reset();
            Job->Keep.Reset();
        });
}

bool HandleVerifyLockAndKey(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    VerifyLater({RequestId, TEXT("manage_ai verify_lock_and_key")}, Payload, [WeakBridge, RequestId, Socket](FVerified& Out) {
        UEngineWireSubsystem* Owner = WeakBridge.Get();
        if (!Owner) return;
        if (Out.bOk) Owner->SendAutomationResponse(Socket, RequestId, true, Out.Message, Out.Result);
        else Owner->SendAutomationError(Socket, RequestId, Out.Message, Out.Code);
    });
    return true;
}
} // namespace McpLevelLocks
