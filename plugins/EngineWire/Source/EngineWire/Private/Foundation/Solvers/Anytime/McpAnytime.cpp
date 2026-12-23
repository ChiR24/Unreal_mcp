// Copyright (c) 2025 EngineWire Contributors
//
// McpAnytime.h. A hop is posted to the game thread and the worker waits on an event; if the wait times out the hop is
// abandoned by one atomic exchange, so a hop that starts late never runs against a worker that has left. A settled hop
// looks at the engine's asset compiles and runs its work in the same hop, so none can start between the look and the work.
// The request's principal is active only while its handler is dispatched, so Launch keeps a copy of it and makes it
// active again in every hop and in the commit: a path-restricted caller's deferred reads and writes stay in its paths. The
// request's brackets are closed by then too, and the commit opens them again: without them its moves were the user's own.
#include "Foundation/Solvers/Anytime/McpAnytime.h"

#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AssetCompilingManager.h"
#include "Async/Async.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include <atomic>

namespace McpAnytime
{
namespace
{
thread_local FMeter* Current = nullptr;
// The caller whose solve this worker runs (Launch): made the active principal in each of its hops.
thread_local const FMcpCapabilityPrincipal* Caller = nullptr;
// The worker's sleep between looks at the engine's asset compiles: a few frames, so the game thread ticks between them.
constexpr float LookSeconds = 0.05f;

// One hop's state, shared by the worker and the game-thread task: 0 posted, 1 running, 2 abandoned, 3 done.
struct FHop
{
    std::atomic<int32> State{0};
    FEvent* Done = FPlatformProcess::GetSynchEventFromPool(true);
    ~FHop() { FPlatformProcess::ReturnSynchEventToPool(Done); }
};
} // namespace

void FMeter::Add(double Ms)
{
    ++Hops;
    MaxMs = FMath::Max(MaxMs, Ms);
    TotalMs += Ms;
}

void FMeter::AddWait(double Ms)
{
    MaxWaitMs = FMath::Max(MaxWaitMs, Ms);
    WaitMs += Ms;
}

double WaitedSeconds() { return Current ? (Current->WaitMs + Current->SettleMs) / 1000.0 : 0.0; }

double SolveLeft(double Ends, double WaitedAt)
{
    double End = Ends + WaitedSeconds() - WaitedAt;
    if (Current && Current->HardEnd > 0.0) End = FMath::Min(End, Current->HardEnd);
    return End - FPlatformTime::Seconds();
}

FMeterScope::FMeterScope(FMeter& Meter) : Before(Current) { Current = &Meter; }
FMeterScope::~FMeterScope() { Current = Before; }

bool OnGameThread(TFunctionRef<void()> Fn, double TimeoutSeconds)
{
    FMeter* Meter = Current;
    const auto Timed = [&Fn, Meter]() {
        const double Began = FPlatformTime::Seconds();
        Fn();
        if (Meter) Meter->Add((FPlatformTime::Seconds() - Began) * 1000.0);
    };
    if (IsInGameThread())
    {
        Timed();
        return true;
    }
    const TSharedRef<FHop, ESPMode::ThreadSafe> Hop = MakeShared<FHop, ESPMode::ThreadSafe>();
    const TFunctionRef<void()>* Run = &Fn;
    const double PostedAt = FPlatformTime::Seconds();
    // Read only while the hop runs, and the worker (whose Launch holds the principal) waits for a hop that started.
    const FMcpCapabilityPrincipal* Principal = Caller;
    AsyncTask(ENamedThreads::GameThread, [Hop, Run, Meter, PostedAt, Principal]() {
        int32 Posted = 0;
        if (!Hop->State.compare_exchange_strong(Posted, 1)) return; // abandoned: the worker has left
        const double Began = FPlatformTime::Seconds();
        {
            const McpCapabilityPrincipal::FActiveRequestScope As(Principal);
            (*Run)();
        }
        if (Meter)
        {
            Meter->Add((FPlatformTime::Seconds() - Began) * 1000.0);
            Meter->AddWait((Began - PostedAt) * 1000.0);
        }
        Hop->State = 3;
        Hop->Done->Trigger();
    });
    if (Hop->Done->Wait(FTimespan::FromSeconds(TimeoutSeconds))) return true;
    int32 Posted = 0;
    if (Hop->State.compare_exchange_strong(Posted, 2)) return false;
    Hop->Done->Wait(); // it started just as the wait ran out: it finishes against this worker
    return true;
}

bool OnGameThreadSettled(TFunctionRef<void()> Fn, double WaitSeconds)
{
    FMeter* Meter = Current;
    if (IsInGameThread()) return OnGameThread(Fn);
    const double Began = FPlatformTime::Seconds();
    double Ends = Began + FMath::Max(0.0, WaitSeconds - (Meter ? Meter->SettleMs / 1000.0 : 0.0));
    if (Meter && Meter->HardEnd > 0.0) Ends = FMath::Min(Ends, Meter->HardEnd);
    bool bRan = false;
    for (;;)
    {
        const double PostedAt = FPlatformTime::Seconds();
        const bool bLast = PostedAt >= Ends;
        bool bTaken = false;
        {
            // Each look is a hop of its own, left out of the meter; the hop that runs Fn is metered here.
            const TGuardValue<FMeter*> Unmetered(Current, nullptr);
            bTaken = OnGameThread([&]() {
                if (!bLast && FAssetCompilingManager::Get().GetNumRemainingAssets() > 0) return;
                const double Start = FPlatformTime::Seconds();
                Fn();
                bRan = true;
                if (Meter)
                {
                    Meter->Add((FPlatformTime::Seconds() - Start) * 1000.0);
                    Meter->AddWait((Start - PostedAt) * 1000.0);
                    Meter->SettleMs += (PostedAt - Began) * 1000.0;
                }
            });
        }
        if (bRan || !bTaken) return bRan;
        if (IsEngineExitRequested()) return false;
        FPlatformProcess::Sleep(LookSeconds);
    }
}

void Launch(FMeter& Meter, const FCall& Call, TUniqueFunction<void()> Work, TUniqueFunction<void()> Commit)
{
    FMeter* Metered = &Meter;
    const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
    TSharedPtr<const FMcpCapabilityPrincipal, ESPMode::ThreadSafe> Principal;
    if (Active) Principal = MakeShared<FMcpCapabilityPrincipal, ESPMode::ThreadSafe>(*Active);
    Async(EAsyncExecution::Thread, [Metered, Principal, Call, Work = MoveTemp(Work), Commit = MoveTemp(Commit)]() mutable {
        {
            const FMeterScope Scope(*Metered);
            const TGuardValue<const FMcpCapabilityPrincipal*> As(Caller, Principal.Get());
            Work();
        }
        AsyncTask(ENamedThreads::GameThread, [Principal, Call, Commit = MoveTemp(Commit)]() mutable {
            // Shared: met inside another request's dispatch, it waits for the editor's next tick (RunLatentReply).
            const TSharedRef<TUniqueFunction<void()>> Held = MakeShared<TUniqueFunction<void()>>(MoveTemp(Commit));
            const TFunction<void()> Run = [Principal, Held]() {
                const McpCapabilityPrincipal::FActiveRequestScope As(Principal.Get());
                (*Held)();
            };
            UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
            if (Bridge) Bridge->RunLatentReply(Call.RequestId, Call.Action, Run);
            else Run(); // the editor is closing: nothing to attribute, but what Commit holds is still released
        });
    });
}
} // namespace McpAnytime
