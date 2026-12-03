// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/AI/Reach/McpReach.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "Foundation/Solvers/Anytime/McpWorldWatch.h"
#include "UObject/StrongObjectPtr.h"

class AActor;

// prove_reachable off the game thread: read on the game thread (McpReachHandler.cpp), the graph built and searched
// on a worker (McpReachSearch.cpp) under a watch on the area searched, the answer sent back on the game thread.
namespace McpReach
{
/** One prove_reachable call. */
struct FReachJob
{
    TSharedPtr<FJsonObject> Payload;
    UWorld* World = nullptr; // used only inside the watch's uses
    FString PawnName, StartName;
    FMover Mover;
    FVector Start = FVector::ZeroVector;
    TArray<FVector> Goals, Tops;
    TArray<FString> GoalNames;
    FBox Bounds = FBox(ForceInit);
    double Margin = 0.0;
    double Began = 0.0, Deadline = 0.0, SolvedAt = 0.0, ReadMs = 0.0;
    int32 MaxCells = 0;
    int32 Redone = 0;
    TArray<const AActor*> Ignore;
    /** Made and released on the game thread only. */
    TUniquePtr<McpAnytime::FWorldWatch> Watch;
    TUniquePtr<TArray<TStrongObjectPtr<UObject>>> Keep;
    McpAnytime::FMeter Meter;
    // The answer: Result and Message, or Code and Message for a refusal.
    TSharedPtr<FJsonObject> Result;
    FString Message, Code;
};


/** The graph over the job's area, widened while the floor reached runs past it, searched from the start to each goal:
    the job's Result and Message, or Code and Message for a refusal. Worker thread. */
void Search(FReachJob& Job);
} // namespace McpReach
