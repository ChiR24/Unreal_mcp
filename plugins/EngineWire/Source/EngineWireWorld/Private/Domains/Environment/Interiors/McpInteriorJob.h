// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/ControlActor/Relations/McpArrange.h"
#include "Domains/Environment/Interiors/McpInteriorBrief.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// compile_interior off the game thread (McpAnytime.h): the room and its pieces are read on the game thread
// (StartCompile, McpInteriorCompile.cpp), laid out on a worker (SolveJob: CP-SAT, the nav mesh rounds in short hops back,
// the nearest rooms that hold, the brief's proofs, the anneal of what stands on another), and committed on the game
// thread (CommitJob, McpInteriorCommit.cpp) once what the call read is checked unchanged; when it changed, the call is
// read and solved again, at most twice. navCells fit changes the level between two halves of the solve, in the call's own
// brackets like the commit. One deadline, fixed when the call is read, bounds every stage together.
namespace McpInterior
{
// The nav mesh builds a solve makes past its budget (the probe world's first build and the last walk), as the deadline
// allows for them.
constexpr double NavAllowanceSeconds = 5.0;

struct FCompileJob
{
    // As read on the game thread.
    TSharedPtr<FJsonObject> Payload;
    TWeakObjectPtr<UWorld> World;
    FLayoutSpec Spec;
    TArray<FAsked> Asked;
    TArray<AActor*> Obstacles;
    TArray<McpArrange::FGoal> Goals;
    TArray<FString> Texts;          // the relations as audit_interior judges them, "on" included
    TArray<FBriefRule> Brief, Checked;
    int32 Rounds = 0;
    int32 Count = 0;                // corrections asked
    double CorrectionSeconds = 0.0;
    double AskedWalkway = 60.0;
    double FittedFrom = 0.0;        // cm: the level's nav cells before navCells fit made them finer, in an earlier read too; 0 as they were
    bool bFit = false;
    bool bDry = false;
    double Start = 0.0;             // FPlatformTime
    double Deadline = 0.0;          // FPlatformTime: every stage ends by it
    uint32 Snapshot = 0;            // what the call read, as SnapshotOf hashes it
    int32 Redone = 0;               // times read and solved again since the room changed under it
    double PrepareMs = 0.0;
    /** The meshes and actors the worker's hops use, held from collection; made and released on the game thread only. */
    TUniquePtr<TArray<TStrongObjectPtr<UObject>>> Keep;

    // As solved on the worker.
    FLayout Layout;
    FNavCheck Nav;
    double Cell = 0.0, Walkway = 0.0;
    FString FitWhy;
    bool bFitAsked = false;         // the level's nav mesh was to be set to Cell: the solve goes on from there
    bool bFitted = false;
    TArray<FCorrection> Found;
    TArray<FString> Tried;
    TArray<FBriefCheck> Checks;
    int32 SettleSteps = 0;
    double SolvedAt = 0.0;          // FPlatformTime
    McpAnytime::FMeter Meter;       // the game thread's share of the solve
};

/** Reads the call and starts its solve on a worker (Redone: times the room changed under it before; FittedFrom as the
    job's, from the read before). */
bool StartCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, int32 Redone, double FittedFrom = 0.0);
/** What a call that lays nothing leaves changed: navCells fit had set the level's nav mesh to finer cells. Empty when not. */
FString FittedNote(double FittedFrom);
/** The solve, off the game thread, under the job's meter (McpAnytime::Launch). */
void SolveJob(FCompileJob& Job);
/** On the game thread: the room as solved laid and proved, or, when what the call read changed, the call again. */
void CommitJob(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FCompileJob& Job);
/** A hash of what the call read from the level: the room (its floor, walls and doors), the actors asked and obstacles
    where they stand and what they draw; 0 when the level is gone. Game thread. */
uint32 SnapshotOf(const FCompileJob& Job);
} // namespace McpInterior
