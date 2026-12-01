// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/LockKey/McpLockKeyGraph.h"

#include "Algo/Reverse.h"

namespace McpLockKey
{
namespace
{
int32 CountBits(uint64 Bits)
{
    int32 Count = 0;
    for (; Bits; Bits &= Bits - 1)
    {
        ++Count;
    }
    return Count;
}

class FSearch
{
public:
    explicit FSearch(const FProblem& InProblem) : Problem(InProblem)
    {
        PassagesFrom.SetNum(Problem.NumRooms);
        LocksAt.SetNum(Problem.NumRooms);
        KeysIn.SetNum(Problem.NumRooms);
        for (const FPassage& Passage : Problem.Passages)
        {
            PassagesFrom[Passage.From].Add(Passage.To);
        }
        for (int32 Lock = 0; Lock < Problem.Locks.Num(); ++Lock)
        {
            const FLock& L = Problem.Locks[Lock];
            LocksAt[L.A].Add(Lock);
            if (L.B != L.A)
            {
                LocksAt[L.B].Add(Lock);
            }
            if (L.bConsumesKey)
            {
                SpentBy.FindOrAdd(L.KeyType) |= uint64(1) << Lock;
            }
        }
        for (int32 Key = 0; Key < Problem.Keys.Num(); ++Key)
        {
            KeysIn[Problem.Keys[Key].Room].Add(Key);
            KeysOf.FindOrAdd(Problem.Keys[Key].KeyType) |= uint64(1) << Key;
        }
        Graph.AllGoals = (1u << Problem.Goals.Num()) - 1u;
    }

    FGraph Run()
    {
        FNode First;
        Arrive(First.State, Problem.Start, First.Steps);
        Add(MoveTemp(First), INDEX_NONE);
        for (int32 At = 0; At < Graph.Nodes.Num(); ++At)
        {
            if (Graph.Nodes.Num() > Problem.MaxStates)
            {
                return MoveTemp(Graph); // bExhausted stays false: the rest was not searched
            }
            Expand(At);
        }
        Graph.bExhausted = true;
        return MoveTemp(Graph);
    }

private:
    // Entering a room takes its keys and reaches its goals.
    void Arrive(FState& State, int32 Room, TArray<FStep, TInlineAllocator<2>>& Steps) const
    {
        State.Room = Room;
        for (const int32 Key : KeysIn[Room])
        {
            if (!(State.Taken & (uint64(1) << Key)))
            {
                State.Taken |= uint64(1) << Key;
                Steps.Add({EStep::Take, Key, Room});
            }
        }
        for (int32 Goal = 0; Goal < Problem.Goals.Num(); ++Goal)
        {
            if (Problem.Goals[Goal] == Room)
            {
                State.Reached |= 1u << Goal;
            }
        }
    }

    // Keys of Type held: taken, less those spent on the consuming locks of that type already opened.
    int32 Held(const FState& State, int32 Type) const
    {
        const uint64* Keys = KeysOf.Find(Type);
        const uint64* Spent = SpentBy.Find(Type);
        return (Keys ? CountBits(State.Taken & *Keys) : 0) - (Spent ? CountBits(State.Opened & *Spent) : 0);
    }

    void Add(FNode&& Node, int32 From)
    {
        if (const int32* Known = Index.Find(Node.State))
        {
            Graph.Edges.Add({From, *Known});
            return;
        }
        Node.Parent = From;
        const int32 New = Graph.Nodes.Add(MoveTemp(Node));
        Index.Add(Graph.Nodes[New].State, New);
        if (From != INDEX_NONE)
        {
            Graph.Edges.Add({From, New});
        }
    }

    void Expand(int32 At)
    {
        const FState State = Graph.Nodes[At].State;
        auto Enter = [this, &State, At](int32 Room, const FStep& Step)
        {
            FNode Next;
            Next.State = State;
            Next.Steps.Add(Step);
            Arrive(Next.State, Room, Next.Steps);
            Add(MoveTemp(Next), At);
        };
        for (const int32 To : PassagesFrom[State.Room])
        {
            Enter(To, {EStep::Walk, INDEX_NONE, To});
        }
        for (const int32 Lock : LocksAt[State.Room])
        {
            const FLock& L = Problem.Locks[Lock];
            if (State.Opened & (uint64(1) << Lock))
            {
                const int32 Other = L.A == State.Room ? L.B : L.A;
                Enter(Other, {EStep::Through, Lock, Other});
            }
            else if (Held(State, L.KeyType) > 0)
            {
                FNode Next;
                Next.State = State;
                Next.State.Opened |= uint64(1) << Lock;
                Next.Steps.Add({EStep::Open, Lock, State.Room});
                Add(MoveTemp(Next), At);
            }
        }
    }

    const FProblem& Problem;
    FGraph Graph;
    TArray<TArray<int32>> PassagesFrom, LocksAt, KeysIn;
    TMap<int32, uint64> KeysOf, SpentBy;
    TMap<FState, int32> Index;
};
} // namespace

FGraph Explore(const FProblem& Problem)
{
    return FSearch(Problem).Run();
}

TArray<FStep> Trace(const FGraph& Graph, int32 At)
{
    TArray<FStep> Steps;
    for (; At != INDEX_NONE; At = Graph.Nodes[At].Parent)
    {
        for (int32 Step = Graph.Nodes[At].Steps.Num() - 1; Step >= 0; --Step)
        {
            Steps.Add(Graph.Nodes[At].Steps[Step]);
        }
    }
    Algo::Reverse(Steps);
    return Steps;
}
} // namespace McpLockKey
