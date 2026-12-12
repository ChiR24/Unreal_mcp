// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/ControlActor/Relations/McpArrange.h"
#include "Domains/ControlActor/Relations/McpRelations.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "UObject/StrongObjectPtr.h"

class FJsonValue;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// arrange_by_relations off the game thread (McpAnytime.h): the relations are read and the scene around their actors
// collected on the game thread (McpArrange.cpp, StartArrange), the anneal runs on a worker, and the moves are made and
// judged back on the game thread (McpArrangeCommit.cpp) once the scene collected is checked unchanged; when it changed,
// it is collected and annealed again, at most twice.
namespace McpRelations
{
struct FArrangeAsked
{
    FString Text;
    FString Kind;
    AActor* Subject = nullptr;
    AActor* Object = nullptr;
    double Within = 100.0;
};

struct FArrangeJob
{
    // As read on the game thread.
    TArray<FString> Texts;
    TArray<FArrangeAsked> Asked;
    TSet<AActor*> Involved; // every actor a relation names, and actorNames
    TSet<AActor*> Movers;
    TArray<TSharedPtr<FJsonValue>> Skipped; // pinned, with why
    bool bDryRun = false;
    int32 Seed = 0;
    double Start = 0.0; // FPlatformTime
    int32 Redone = 0;
    double ReadMs = 0.0;
    /** The scene collected: its bodies, the relations between them, and its hash (SceneOf). */
    TArray<McpArrange::FBody> Bodies;
    TArray<McpArrange::FGoal> Goals;
    uint32 Snapshot = 0;
    int32 InScope = 0;    // actors within reach of the job's actors
    int32 Considered = 0; // of them, the nearest the plan kept clear of (at most 400)
    /** The actors the bodies stand for, held from collection while the worker anneals; made and released on the game
        thread only. */
    TUniquePtr<TArray<TStrongObjectPtr<UObject>>> Keep;

    // As annealed on the worker.
    McpArrange::FSolve Solve;
    double SolvedAt = 0.0;
    McpAnytime::FMeter Meter;
};

/** The scene around the job's actors, collected (OutItems) and hashed where each stands and what it draws; 0 when an
    actor is gone or Play In Editor runs. Game thread. */
uint32 SceneOf(const FArrangeJob& Job, TArray<FItem>* OutItems, int32* OutInScope = nullptr);
/** Collects the scene around the job's actors into its bodies and goals and anneals them on a worker; false (with the
    error sent) when an actor is gone or draws nothing. */
bool StartArrange(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FArrangeJob, ESPMode::ThreadSafe>& Job);
/** On the game thread: the plan made and judged, or, when the scene changed, collected and annealed again. */
void CommitArrange(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FArrangeJob, ESPMode::ThreadSafe>& Job);
} // namespace McpRelations
