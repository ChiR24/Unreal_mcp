// Copyright (c) 2025 EngineWire Contributors
//
// McpAnytime.h. A hop is posted to the game thread and the worker waits on an event; if the wait times out the hop is
// abandoned by one atomic exchange, so a hop that starts late never runs against a worker that has left. A settled hop
// looks at the engine's asset compiles and runs its work in the same hop, so none can start between the look and the work.
#include "Foundation/Solvers/Anytime/McpAnytime.h"

#include "AssetCompilingManager.h"
#include "Async/Async.h"
#include "CoreGlobals.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include <atomic>

namespace McpAnytime
{
namespace
{
thread_local FMeter* Current = nullptr;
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
    AsyncTask(ENamedThreads::GameThread, [Hop, Run, Meter, PostedAt]() {
        int32 Posted = 0;
        if (!Hop->State.compare_exchange_strong(Posted, 1)) return; // abandoned: the worker has left
        const double Began = FPlatformTime::Seconds();
        (*Run)();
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

void Launch(FMeter& Meter, TUniqueFunction<void()> Work, TUniqueFunction<void()> Commit)
{
    FMeter* Metered = &Meter;
    Async(EAsyncExecution::Thread, [Metered, Work = MoveTemp(Work), Commit = MoveTemp(Commit)]() mutable {
        {
            const FMeterScope Scope(*Metered);
            Work();
        }
        AsyncTask(ENamedThreads::GameThread, [Commit = MoveTemp(Commit)]() mutable { Commit(); });
    });
}
} // namespace McpAnytime
