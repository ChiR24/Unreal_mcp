// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Lock-and-key reachability (Foundation/Solvers): an exhaustive breadth-first search over the states a player can be in
// (the room they stand in, the locks they opened, the keys they picked up, the goals they reached) of a level read as
// rooms joined by passages and locked doors. It proves every goal reachable from the start, and that no order of
// spending keys strands the player: every state the search can reach must still reach every goal not yet reached. A
// state that cannot is a soft-lock, returned with the shortest sequence of moves from the start that ends in it.
//
// A passage is one-way (a drop from a ledge is walked down, never up); a lock, once open, is walked both ways. Picking a
// key up never hurts (more keys only add moves), so a room's keys are taken on entering it. A lock that consumes its key
// spends one key of its type; one that does not (a keycard) only needs one held. The search is exact; it stops at
// MaxStates and then says so (bExhausted false), since a soft-lock in the part not searched cannot be ruled out.
namespace McpLockKey
{
constexpr int32 MaxLocks = 64;
constexpr int32 MaxKeys = 64;
constexpr int32 MaxGoals = 16;

struct FPassage
{
    int32 From = 0;
    int32 To = 0;
};

struct FLock
{
    int32 A = 0;
    int32 B = 0;
    int32 KeyType = 0;
    bool bConsumesKey = false;
};

struct FPickup
{
    int32 Room = 0;
    int32 KeyType = 0;
};

struct FProblem
{
    int32 NumRooms = 0;
    int32 Start = 0;
    TArray<FPassage> Passages;
    TArray<FLock> Locks;
    TArray<FPickup> Keys;
    TArray<int32> Goals; // rooms, each to be reached at least once
    int32 MaxStates = 1 << 20;
};

enum class EStep : uint8
{
    Walk,    // into Room along a passage
    Through, // into Room through the open lock Index
    Open,    // open the lock Index from Room
    Take,    // pick up the key Index in Room
};

struct FStep
{
    EStep Kind = EStep::Walk;
    int32 Index = INDEX_NONE;
    int32 Room = 0;
};

struct FResult
{
    FString Error;          // the problem cannot be searched (out of range, too many locks, keys or goals)
    bool bExhausted = false; // every reachable state was searched
    int32 States = 0;
    TArray<bool> RoomReached;
    TArray<bool> GoalReached; // per FProblem::Goals entry
    TArray<bool> KeyTaken;
    TArray<bool> LockOpened;
    bool bAllGoals = false; // one play reaches every goal (GoalReached asks each goal on its own)
    TArray<FStep> Witness; // the shortest play that reaches every goal; empty when none does
    bool bSoftLock = false;
    TArray<FStep> SoftLockTrace; // the shortest play from the start into a soft-lock
    TArray<int32> SoftLockMissing; // indices into FProblem::Goals the soft-locked player can no longer reach
};

ENGINEWIRE_API FResult Solve(const FProblem& Problem);
} // namespace McpLockKey
