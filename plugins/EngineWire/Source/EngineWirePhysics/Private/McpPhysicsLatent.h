// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Async/Async.h"
#include "CoreMinimal.h"
#include "EngineWireSubsystem.h"
#include "Async/TaskGraphInterfaces.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Long proofs and searches of the Physics pack (an orbit clearance proof, a puzzle's answer set search) run off the
// game thread, so the editor keeps drawing and answering other calls while they work. The handler reads the call and
// the level on the game thread, hands the worker plain data only (no UObject, no engine state), and answers when the
// worker is done, back on the game thread as the request's latent reply: the caller's paths, the undo ledger and the
// change journal hold for whatever that reply then writes, as for a direct one. The handler returns true at once.
namespace McpPhysicsLatent
{
/** A wall-clock deadline that one request's whole work shares (every round, solve and shrink step of it). It also
 *  passes once the editor is asked to quit, so work stops well before the engine tears down the task graph. */
struct FDeadline
{
    double Start = FPlatformTime::Seconds();
    double End = Start;
    explicit FDeadline(double Seconds) : End(Start + FMath::Max(0.0, Seconds)) {}
    double Left() const { return IsEngineExitRequested() ? 0.0 : FMath::Max(0.0, End - FPlatformTime::Seconds()); }
    bool Passed() const { return IsEngineExitRequested() || FPlatformTime::Seconds() >= End; }
    double Spent() const { return FPlatformTime::Seconds() - Start; }
};

/** Work on a worker thread, then Then on the game thread as the request's latent reply. Nothing is sent when the
 *  editor is quitting or the subsystem went away meanwhile. Work must not touch a UObject; Then must re-find any object
 *  it needs (by a weak pointer or a name), since the level may have changed while Work ran. */
template <typename TResult>
void Run(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action, TFunction<TResult()> Work,
         TFunction<void(UEngineWireSubsystem&, TResult&)> Then)
{
    const TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
    Async(EAsyncExecution::Thread, [Owner, RequestId, Action, Work = MoveTemp(Work), Then = MoveTemp(Then)]()
    {
        const TSharedRef<TResult> Result = MakeShared<TResult>(Work());
        if (IsEngineExitRequested() || !FTaskGraphInterface::IsRunning())
        {
            return; // the editor is quitting: no game thread will run a reply
        }
        AsyncTask(ENamedThreads::GameThread, [Owner, RequestId, Action, Then, Result]()
        {
            if (UEngineWireSubsystem* Self = Owner.Get())
            {
                Self->RunLatentReply(RequestId, Action, [Self, Then, Result]() { Then(*Self, *Result); });
            }
        });
    });
}
} // namespace McpPhysicsLatent
