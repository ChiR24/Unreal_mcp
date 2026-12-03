// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

// Engines off the game thread: an engine solves on a worker against what the game thread read for it, and reaches
// back for the engine work that has to run there (a nav mesh build in a world of its own) in short hops, each timed, so
// the editor keeps drawing while it searches; the result is committed back on the game thread.
namespace McpAnytime
{
// The game thread's share of one solve: how many hops it took and the longest and total time they held it.
struct ENGINEWIRE_API FMeter
{
    int32 Hops = 0;
    double MaxMs = 0.0;
    double TotalMs = 0.0;
    double WaitMs = 0.0;    // the worker's wait for the game thread to take its hops, the hops' own time apart
    double MaxWaitMs = 0.0;
    double HardEnd = 0.0;   // FPlatformTime: no solve runs past it (0: none)
    void Add(double Ms);
    void AddWait(double Ms);
};

/** While it lives, this thread's hops are timed into Meter. */
class ENGINEWIRE_API FMeterScope
{
public:
    explicit FMeterScope(FMeter& Meter);
    ~FMeterScope();

private:
    FMeter* Before = nullptr;
};

/** Runs Fn on the game thread and waits for it (directly when already there), timed into the scope's meter. False, with Fn
    never run, when the game thread does not take it within TimeoutSeconds (the editor closing). */
ENGINEWIRE_API bool OnGameThread(TFunctionRef<void()> Fn, double TimeoutSeconds = 120.0);
/** Seconds this thread's meter has waited for the game thread so far (0 with no meter): a budget for solving alone
    leaves it out. */
ENGINEWIRE_API double WaitedSeconds();
/** Seconds left to solve before Ends, fixed when this thread had waited WaitedAt: the game thread's waits since are
    given back, so a solve's budget is solving time whatever the editor's frame rate, though never past the meter's
    HardEnd. */
ENGINEWIRE_API double SolveLeft(double Ends, double WaitedAt);
/** Work on a worker thread, timed into Meter (which outlives both), then Commit on the game thread, always: Commit
    releases what the game thread made for the work, whether or not there is still anyone to reply to. */
ENGINEWIRE_API void Launch(FMeter& Meter, TUniqueFunction<void()> Work, TUniqueFunction<void()> Commit);
} // namespace McpAnytime
