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
    double SettleMs = 0.0;  // the worker's wait for the engine's asset compiles before its build hops (OnGameThreadSettled)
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
/** The longest one meter's build hops wait in all for the engine's asset compiles (OnGameThreadSettled). */
constexpr double SettleSeconds = 5.0;
/** OnGameThread for a hop that builds a nav mesh or reads a level's meshes. A nav mesh build first finishes every asset
    compile still running, the level's own included (ANavigationData::RebuildAll), and reading a mesh that is still
    compiling finishes it, both on the game thread. So the worker waits until the engine has none running, looking in
    short hops while the editor's tick finishes them, and Fn runs in the hop that finds none. Past WaitSeconds for this
    meter in all, or its HardEnd, Fn runs at once. The wait is the meter's SettleMs. On the game thread Fn runs at once. */
ENGINEWIRE_API bool OnGameThreadSettled(TFunctionRef<void()> Fn, double WaitSeconds = SettleSeconds);
/** Seconds this thread's meter has waited for the game thread and the engine's asset compiles so far (0 with no
    meter): a budget for solving alone leaves it out. */
ENGINEWIRE_API double WaitedSeconds();
/** Seconds left to solve before Ends, fixed when this thread had waited WaitedAt: the game thread's waits since are
    given back, so a solve's budget is solving time whatever the editor's frame rate, though never past the meter's
    HardEnd. */
ENGINEWIRE_API double SolveLeft(double Ends, double WaitedAt);
/** Whose work it is: the request's id (a script step's own) and the call as the change journal names it. */
struct FCall
{
    FString RequestId;
    FString Action;
};
/** Work on a worker thread, timed into Meter (which outlives both), then Commit on the game thread, always: Commit
    releases what the game thread made for the work, whether or not there is still anyone to reply to. Commit runs in
    Call's own brackets (UEngineWireSubsystem::RunLatentReply), so what it changes is the call's and not the user's, and a
    reply it sends says what a direct one does (placement, engine warnings, undo). Work's hops run in none: they change
    nothing of the level or an asset. The request's principal active at Launch is active again in each hop and in Commit, so
    their permission checks and resolvers hold a path-restricted caller to its paths. */
ENGINEWIRE_API void Launch(FMeter& Meter, const FCall& Call, TUniqueFunction<void()> Work, TUniqueFunction<void()> Commit);
} // namespace McpAnytime
