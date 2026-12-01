// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Solvers/LockKey/McpLockKey.h"

// The state graph McpLockKey searches, shared by its two halves: McpLockKeySearch.cpp builds it breadth first,
// McpLockKeyVerdict.cpp reads goals, the witness and soft-locks out of it.
namespace McpLockKey
{
struct FState
{
    int32 Room = 0;
    uint64 Opened = 0;
    uint64 Taken = 0;
    uint32 Reached = 0;
    bool operator==(const FState& Other) const
    {
        return Room == Other.Room && Opened == Other.Opened && Taken == Other.Taken && Reached == Other.Reached;
    }
    // The hashes are named from the global namespace (see McpExplore::FCellKey).
    friend uint32 GetTypeHash(const FState& State)
    {
        return HashCombine(HashCombine(::GetTypeHash(State.Room), ::GetTypeHash(State.Opened)),
                           HashCombine(::GetTypeHash(State.Taken), ::GetTypeHash(State.Reached)));
    }
};

struct FNode
{
    FState State;
    int32 Parent = INDEX_NONE;
    TArray<FStep, TInlineAllocator<2>> Steps; // the moves that led here from Parent
};

struct FGraph
{
    TArray<FNode> Nodes;               // breadth-first order: Nodes[0] is the start
    TArray<TPair<int32, int32>> Edges; // every move, from state to state
    uint32 AllGoals = 0;
    bool bExhausted = false;
};

/** Every state reachable from the start, up to Problem.MaxStates. */
FGraph Explore(const FProblem& Problem);

/** The moves from the start to Nodes[At]. */
TArray<FStep> Trace(const FGraph& Graph, int32 At);
} // namespace McpLockKey
