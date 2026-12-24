// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/LockKey/McpLockKeyGraph.h"

namespace McpLockKey
{
namespace
{
FString Check(const FProblem& Problem)
{
    if (Problem.NumRooms <= 0 || Problem.Start < 0 || Problem.Start >= Problem.NumRooms)
    {
        return TEXT("the start is not one of the rooms");
    }
    // mcp-cap: input (refused with an error naming the limits)
    if (Problem.Locks.Num() > MaxLocks || Problem.Keys.Num() > MaxKeys || Problem.Goals.Num() > MaxGoals)
    {
        return FString::Printf(TEXT("at most %d locks, %d keys and %d goals can be searched"), MaxLocks, MaxKeys, MaxGoals);
    }
    if (Problem.Goals.Num() == 0)
    {
        return TEXT("there is no goal to reach");
    }
    auto Room = [&Problem](int32 R) { return R >= 0 && R < Problem.NumRooms; };
    const bool bOutside =
        Problem.Passages.ContainsByPredicate([&Room](const FPassage& P) { return !Room(P.From) || !Room(P.To); }) ||
        Problem.Locks.ContainsByPredicate([&Room](const FLock& L) { return !Room(L.A) || !Room(L.B); }) ||
        Problem.Keys.ContainsByPredicate([&Room](const FPickup& K) { return !Room(K.Room); }) ||
        Problem.Goals.ContainsByPredicate([&Room](int32 G) { return !Room(G); });
    return bOutside ? TEXT("a passage, lock, key or goal names a room that does not exist") : FString();
}

// What any state shows: the rooms, goals, keys and locks some play reaches; and the shortest play that reaches every
// goal, the first such state breadth first.
void Record(const FProblem& Problem, const FGraph& Graph, FResult& Out)
{
    int32 Best = INDEX_NONE;
    for (int32 At = 0; At < Graph.Nodes.Num(); ++At)
    {
        const FState& State = Graph.Nodes[At].State;
        Out.RoomReached[State.Room] = true;
        for (int32 Goal = 0; Goal < Problem.Goals.Num(); ++Goal)
        {
            Out.GoalReached[Goal] |= (State.Reached & (1u << Goal)) != 0;
        }
        for (int32 Key = 0; Key < Problem.Keys.Num(); ++Key)
        {
            Out.KeyTaken[Key] |= (State.Taken & (uint64(1) << Key)) != 0;
        }
        for (int32 Lock = 0; Lock < Problem.Locks.Num(); ++Lock)
        {
            Out.LockOpened[Lock] |= (State.Opened & (uint64(1) << Lock)) != 0;
        }
        if (Best == INDEX_NONE && State.Reached == Graph.AllGoals)
        {
            Best = At;
        }
    }
    Out.bAllGoals = Best != INDEX_NONE;
    if (Out.bAllGoals)
    {
        Out.Witness = Trace(Graph, Best);
    }
}

// Breadth first from Seeds along Links (Links[a] lists the states joined to a), marking Seen.
void Flood(const TArray<TArray<int32>>& Links, TArray<int32> Queue, TBitArray<>& Seen)
{
    for (const int32 Seed : Queue)
    {
        Seen[Seed] = true;
    }
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        for (const int32 Next : Links[Queue[Head]])
        {
            if (!Seen[Next])
            {
                Seen[Next] = true;
                Queue.Add(Next);
            }
        }
    }
}

// A state is a soft-lock when no state it leads to has reached every goal: the edges walked backwards from the states
// that have leave it out. The first one left, breadth first, is the nearest to the start. With no state reaching every
// goal the start itself is stuck, which is an unreachable goal rather than a soft-lock.
void FindSoftLock(const FProblem& Problem, const FGraph& Graph, FResult& Out)
{
    const int32 Count = Graph.Nodes.Num();
    TArray<TArray<int32>> Into, OutOf;
    Into.SetNum(Count);
    OutOf.SetNum(Count);
    for (const TPair<int32, int32>& Edge : Graph.Edges)
    {
        Into[Edge.Value].Add(Edge.Key);
        OutOf[Edge.Key].Add(Edge.Value);
    }
    TArray<int32> Done;
    for (int32 At = 0; At < Count; ++At)
    {
        if (Graph.Nodes[At].State.Reached == Graph.AllGoals)
        {
            Done.Add(At);
        }
    }
    TBitArray<> Live(false, Count);
    Flood(Into, Done, Live);
    const int32 Dead = Live[0] ? Live.Find(false) : INDEX_NONE;
    if (Dead == INDEX_NONE)
    {
        return;
    }
    Out.bSoftLock = true;
    Out.SoftLockTrace = Trace(Graph, Dead);
    TBitArray<> Ahead(false, Count);
    Flood(OutOf, {Dead}, Ahead);
    uint32 Ever = 0;
    for (TConstSetBitIterator<> It(Ahead); It; ++It)
    {
        Ever |= Graph.Nodes[It.GetIndex()].State.Reached;
    }
    for (int32 Goal = 0; Goal < Problem.Goals.Num(); ++Goal)
    {
        if (!(Ever & (1u << Goal)))
        {
            Out.SoftLockMissing.Add(Goal);
        }
    }
}
} // namespace

FResult Solve(const FProblem& Problem)
{
    FResult Out;
    Out.Error = Check(Problem);
    if (!Out.Error.IsEmpty())
    {
        return Out;
    }
    Out.RoomReached.Init(false, Problem.NumRooms);
    Out.GoalReached.Init(false, Problem.Goals.Num());
    Out.KeyTaken.Init(false, Problem.Keys.Num());
    Out.LockOpened.Init(false, Problem.Locks.Num());
    const FGraph Graph = Explore(Problem);
    Out.bExhausted = Graph.bExhausted;
    Out.States = Graph.Nodes.Num();
    Record(Problem, Graph, Out);
    // A soft-lock in the part not searched cannot be ruled out, nor one found in it confirmed: no verdict then.
    if (Graph.bExhausted)
    {
        FindSoftLock(Problem, Graph, Out);
    }
    return Out;
}
} // namespace McpLockKey
