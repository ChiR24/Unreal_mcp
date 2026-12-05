// Copyright (c) 2025 EngineWire Contributors
//
// verify_lock_and_key's rooms (McpLevelLocks.h): which walk groups stand on either side of each lock, and the problem
// the groups, their falls and jumps and the locks pose.

#include "Domains/AI/LockKey/McpLevelLocks.h"

namespace McpLevelLocks
{
namespace
{
// Whether To is reached from From along passages alone.
bool Joined(const McpLockKey::FProblem& Problem, const TArray<TArray<int32>>& Next, int32 From, int32 To)
{
    TArray<bool> Seen;
    Seen.Init(false, Problem.NumRooms);
    TArray<int32> Queue{From};
    Seen[From] = true;
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        if (Queue[Head] == To)
        {
            return true;
        }
        for (const int32 Room : Next[Queue[Head]])
        {
            if (!Seen[Room])
            {
                Seen[Room] = true;
                Queue.Add(Room);
            }
        }
    }
    return false;
}
} // namespace

TArray<FDoor> DoorSides(const McpReach::FGraph& Graph, const TArray<FBox>& Boxes, double Reach, double Rise)
{
    TArray<FDoor> Doors;
    for (const FBox& Box : Boxes)
    {
        const FBox Near = Box.ExpandBy(FVector(Reach, Reach, 0.0));
        TMap<int32, int32> Feet; // room: its feet beside the lock (none for a lock nothing of which blocks)
        for (int32 Node = 0; Box.IsValid && Node < Graph.Feet.Num(); ++Node)
        {
            const FVector& At = Graph.Feet[Node];
            if (At.X >= Near.Min.X && At.X <= Near.Max.X && At.Y >= Near.Min.Y && At.Y <= Near.Max.Y &&
                At.Z >= Box.Min.Z - Rise && At.Z <= Box.Min.Z + Rise)
            {
                ++Feet.FindOrAdd(Graph.Group[Node]);
            }
        }
        Feet.ValueSort([](int32 A, int32 B) { return A > B; });
        FDoor& Door = Doors.AddDefaulted_GetRef();
        Door.Sides = Feet.Num();
        int32 Taken = 0;
        for (const TPair<int32, int32>& Side : Feet)
        {
            (Taken++ == 0 ? Door.A : Door.B) = Side.Key;
            if (Taken == 2)
            {
                break;
            }
        }
        Door.Side = Door.Sides >= 2 ? ESide::Door : Door.Sides == 1 ? ESide::Bypassed : ESide::Nowhere;
    }
    return Doors;
}

McpLockKey::FProblem Pose(const McpReach::FGraph& Graph, const TArray<FDoor>& Doors, const TArray<int32>& DoorKeys,
                          const TArray<bool>& DoorConsumes, TArray<int32>& OutLockOf)
{
    McpLockKey::FProblem Problem;
    Problem.NumRooms = Graph.GroupCount + 1;
    for (int32 Group = 0; Group < Graph.Out.Num(); ++Group)
    {
        for (const TPair<int32, McpReach::FJump>& Move : Graph.Out[Group])
        {
            Problem.Passages.Add({Group, Move.Key});
        }
    }
    OutLockOf.Reset();
    for (int32 Index = 0; Index < Doors.Num(); ++Index)
    {
        if (Doors[Index].Side == ESide::Door)
        {
            Problem.Locks.Add({Doors[Index].A, Doors[Index].B, DoorKeys[Index], DoorConsumes[Index]});
            OutLockOf.Add(Index);
        }
    }
    return Problem;
}

void MarkBypassed(const McpLockKey::FProblem& Problem, const TArray<int32>& LockOf, TArray<FDoor>& Doors)
{
    TArray<TArray<int32>> Next;
    Next.SetNum(Problem.NumRooms);
    for (const McpLockKey::FPassage& Passage : Problem.Passages)
    {
        Next[Passage.From].Add(Passage.To);
    }
    for (int32 Lock = 0; Lock < Problem.Locks.Num(); ++Lock)
    {
        const McpLockKey::FLock& Door = Problem.Locks[Lock];
        if (Joined(Problem, Next, Door.A, Door.B) && Joined(Problem, Next, Door.B, Door.A))
        {
            Doors[LockOf[Lock]].Side = ESide::Bypassed;
        }
    }
}
} // namespace McpLevelLocks
