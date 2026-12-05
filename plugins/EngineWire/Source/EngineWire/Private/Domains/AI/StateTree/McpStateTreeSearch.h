// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/AI/StateTree/McpStateTreeGraph.h"

// The moves of McpStateTreeGraph's system (McpStateTreeSearch.cpp): selection, transition targets and completion over
// active paths, interned as locations. McpStateTreeGraph.cpp runs the search and reads the answers.
namespace McpStateTreeGraph
{
constexpr int32 LocSucceeded = -1;   // stopped by a Succeeded transition
constexpr int32 LocFailed = -2;      // stopped by a Failed transition
constexpr int32 LocNoSelection = -3; // stopped: nothing could be selected from the root
constexpr int32 LocBefore = -4;      // not started
constexpr int32 LabelStart = -1;
constexpr int32 MaxSearchDepth = 64;

struct FTaken
{
    int32 Loc = 0;
    int32 Ref = INDEX_NONE; // the transition that led there; INDEX_NONE: none matched, back to the root
};

// A transition that may fire, with where it can lead.
struct FCandidate
{
    int32 Ref = INDEX_NONE;
    int32 Priority = 0;
    bool bCertain = false; // always fires and always selects
    TArray<int32> Locs;
};

// Keeps the candidates that can win: the first of highest priority does, so one that may fire loses to a certain one
// before it of the same or higher priority and to a certain one after it of higher priority.
void Arbitrate(TArray<FCandidate>& Candidates);

struct FSearch
{
    explicit FSearch(const FProblem& InProblem);

    const FProblem& Problem;
    TArray<FTransitionRef> Refs; // every transition, numbered
    TArray<int32> FirstRef;      // per node, the number of its first transition
    TArray<TArray<int32>> Paths;
    TMap<FString, int32> PathIds;
    TSet<int32> Taken;           // transitions some reachable state can take
    TSet<int32> Emitted;         // locations some move leads to
    TArray<int32> Following;     // states whose transitions are being followed for selection (loop guard)
    bool bTooDeep = false;

    const FNode& Node(int32 Index) const { return Problem.Nodes[Index]; }
    const FTransition& Transition(int32 Ref) const { return Problem.Nodes[Refs[Ref].Node].Transitions[Refs[Ref].Index]; }
    int32 Intern(const TArray<int32>& Path);

    // Each fills Out with the locations it can lead to and answers whether it can also fail to select anything.
    bool Expand(const TArray<int32>& Prefix, int32 State, TArray<int32>& Out);
    bool SelectTo(const TArray<int32>& Active, int32 State, TArray<int32>& Out);
    bool Resolve(const TArray<int32>& Active, int32 Owner, int32 Ref, TArray<int32>& Out);
    bool RootSelect(TArray<int32>& Out);
    // The active path's leaf completing with Outcome (TriggerSucceeded or TriggerFailed): where that leads, and by which
    // transition.
    void Complete(const TArray<int32>& Active, uint8 Outcome, TArray<FTaken>& Out);
    // The system's moves from a location, labelled as McpStateTreeGraph.cpp reads them back.
    void Successors(int32 Loc, TArray<TPair<int32, int32>>& Out);
};
} // namespace McpStateTreeGraph
