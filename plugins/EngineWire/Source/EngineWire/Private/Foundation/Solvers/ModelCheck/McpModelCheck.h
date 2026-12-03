// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Explicit-state model checking (Foundation/Solvers): an exhaustive breadth-first search over the states a finite
// system can reach from its start; the graph it built is then judged by rule set model_check (engine E5,
// Resources/Rules/model_check.dl) with backward reachability and a peel for loops. It answers, each with the shortest
// trace from the start:
// - deadlock: a reachable state with no move out that is not one where the system may stop (IsTerminal),
// - for each goal, whether some play reaches it (EF goal) and whether every play can still reach it (AG EF goal): a
//   reachable state from which no goal state can be reached any more is a soft-lock for that goal,
// - livelock: a reachable state from which no terminal state can be reached (the system runs forever without ending),
//   found the same way, with IsTerminal as the goal,
// - which locations (FState::Loc, such as a State Tree state or a dialogue node) no play ever visits.
// A goal met once should stay met (keep it in the state's bits): a state past the goal then counts as reaching it.
// The search is exact; past MaxStates it stops, says so (bExhausted false), and gives no soft-lock, livelock or
// unreachable verdicts, which the part not searched could overturn. Deadlocks found are real either way.
namespace McpModelCheck
{
constexpr int32 MaxBits = 256;

struct FState
{
    int32 Loc = 0;
    uint64 Bits[4] = {0, 0, 0, 0};

    bool Has(int32 Bit) const { return (Bits[Bit >> 6] >> (Bit & 63)) & 1; }
    void Set(int32 Bit, bool bOn = true)
    {
        const uint64 Mask = uint64(1) << (Bit & 63);
        Bits[Bit >> 6] = bOn ? (Bits[Bit >> 6] | Mask) : (Bits[Bit >> 6] & ~Mask);
    }
    bool operator==(const FState& Other) const
    {
        return Loc == Other.Loc && Bits[0] == Other.Bits[0] && Bits[1] == Other.Bits[1] && Bits[2] == Other.Bits[2] && Bits[3] == Other.Bits[3];
    }
    friend uint32 GetTypeHash(const FState& State)
    {
        uint32 Hash = ::GetTypeHash(State.Loc);
        for (const uint64 Word : State.Bits)
        {
            Hash = HashCombine(Hash, ::GetTypeHash(Word));
        }
        return Hash;
    }
};

struct FMove
{
    int32 Label = INDEX_NONE; // the caller's name for the move (a transition, a choice), carried into traces
    FState To;
};

struct FModel
{
    FState Initial;
    TFunction<void(const FState&, TArray<FMove>&)> Successors;
    TFunction<bool(const FState&)> IsTerminal;           // may stop here; unset: no state is terminal
    TArray<TFunction<bool(const FState&)>> Goals;
    int32 NumLocations = 0;                             // > 0: report the locations in [0, NumLocations) never visited
    int32 MaxStates = 1 << 20;
};

struct FTrace
{
    TArray<int32> Labels;  // the moves, in order
    TArray<FState> States; // the start, then the state each move led to (Labels.Num() + 1 entries)
};

struct FGoalResult
{
    bool bReachable = false; // some play reaches it
    FTrace Witness;          // the shortest such play
    bool bSoftLock = false;  // some reachable state can no longer reach it
    FTrace SoftLock;         // the shortest play into such a state
};

struct FResult
{
    bool bExhausted = false;
    int32 States = 0;
    int32 Edges = 0;
    int32 Deadlocks = 0;          // reachable non-terminal states with no move out
    FTrace Deadlock;              // the shortest play into one
    bool bLivelock = false;       // a reachable loop a play can circle forever without reaching a terminal state (IsTerminal set only)
    FTrace Livelock;
    TArray<FGoalResult> Goals;    // per FModel::Goals
    TArray<int32> Unvisited;      // locations never visited (NumLocations > 0, exhausted only)
    FString Error;                // the rule set did not load (a broken install): no verdicts
};

ENGINEWIRE_API FResult Check(const FModel& Model);
} // namespace McpModelCheck
