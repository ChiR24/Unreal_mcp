// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Interaction/Dialogue/McpDialogueGraph.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

namespace McpDialogueGraph
{
namespace
{
bool IsEnd(const FNode& Node)
{
    return Node.bEnd || Node.Choices.Num() == 0;
}

FString Validate(const FProblem& Problem)
{
    const int32 NumFlags = Problem.Flags.Num();
    const int32 NumNodes = Problem.Nodes.Num();
    if (NumFlags > McpModelCheck::MaxBits)
    {
        return FString::Printf(TEXT("%d flags; at most %d"), NumFlags, McpModelCheck::MaxBits);
    }
    if (Problem.Start < 0 || Problem.Start >= NumNodes)
    {
        return TEXT("the start node is out of range");
    }
    auto InRange = [NumFlags](const TArray<int32>& Flags) { return Algo::AllOf(Flags, [NumFlags](int32 F) { return F >= 0 && F < NumFlags; }); };
    if (!InRange(Problem.StartFlags) || !InRange(Problem.FreeFlags))
    {
        return TEXT("a starting or free flag is out of range");
    }
    for (const FNode& Node : Problem.Nodes)
    {
        for (const FChoice& Choice : Node.Choices)
        {
            const bool bNextOk = Choice.Next == INDEX_NONE || (Choice.Next >= 0 && Choice.Next < NumNodes);
            if (!bNextOk || !InRange(Choice.Requires) || !InRange(Choice.Forbids) || !InRange(Choice.Sets) || !InRange(Choice.Clears))
            {
                return FString::Printf(TEXT("a choice of node %s names a node or flag out of range"), *Node.Id);
            }
        }
    }
    return FString();
}

TArray<FStep> Steps(const McpModelCheck::FTrace& Trace, const TArray<FStep>& ByLabel)
{
    TArray<FStep> Out;
    for (const int32 Label : Trace.Labels)
    {
        if (ByLabel.IsValidIndex(Label))
        {
            Out.Add(ByLabel[Label]);
        }
    }
    return Out;
}
} // namespace

FResult Check(const FProblem& Problem)
{
    FResult Result;
    Result.Error = Validate(Problem);
    if (!Result.Error.IsEmpty())
    {
        return Result;
    }
    const int32 NumNodes = Problem.Nodes.Num();
    const int32 Before = NumNodes;   // assuming the free flags
    const int32 Over = NumNodes + 1; // the conversation has ended
    // One label per choice of each node, then one per free flag; the move from Before to the start has none.
    TArray<FStep> ByLabel;
    TArray<int32> FirstLabel;
    for (int32 Node = 0; Node < NumNodes; ++Node)
    {
        FirstLabel.Add(ByLabel.Num());
        for (int32 Choice = 0; Choice < Problem.Nodes[Node].Choices.Num(); ++Choice)
        {
            ByLabel.Add({Node, Choice, INDEX_NONE});
        }
    }
    const int32 FlagLabels = ByLabel.Num();
    for (const int32 Flag : Problem.FreeFlags)
    {
        ByLabel.Add({Problem.Start, INDEX_NONE, Flag});
    }

    McpModelCheck::FModel Model;
    Model.Initial.Loc = Before;
    for (const int32 Flag : Problem.StartFlags)
    {
        Model.Initial.Set(Flag);
    }
    Model.MaxStates = Problem.MaxStates;
    Model.NumLocations = NumNodes;
    Model.Successors = [&](const McpModelCheck::FState& State, TArray<McpModelCheck::FMove>& Out)
    {
        if (State.Loc == Over)
        {
            return;
        }
        if (State.Loc == Before)
        {
            for (int32 Free = 0; Free < Problem.FreeFlags.Num(); ++Free)
            {
                if (!State.Has(Problem.FreeFlags[Free]))
                {
                    McpModelCheck::FMove& Assume = Out.AddDefaulted_GetRef();
                    Assume.Label = FlagLabels + Free;
                    Assume.To = State;
                    Assume.To.Set(Problem.FreeFlags[Free]);
                }
            }
            McpModelCheck::FMove& Begin = Out.AddDefaulted_GetRef();
            Begin.To = State;
            Begin.To.Loc = Problem.Start;
            return;
        }
        const FNode& Node = Problem.Nodes[State.Loc];
        for (int32 Index = 0; Index < Node.Choices.Num(); ++Index)
        {
            const FChoice& Choice = Node.Choices[Index];
            if (!Algo::AllOf(Choice.Requires, [&State](int32 F) { return State.Has(F); }) ||
                Algo::AnyOf(Choice.Forbids, [&State](int32 F) { return State.Has(F); }))
            {
                continue;
            }
            McpModelCheck::FMove& Move = Out.AddDefaulted_GetRef();
            Move.Label = FirstLabel[State.Loc] + Index;
            Move.To = State;
            for (const int32 F : Choice.Clears)
            {
                Move.To.Set(F, false);
            }
            for (const int32 F : Choice.Sets)
            {
                Move.To.Set(F);
            }
            Move.To.Loc = Choice.Next == INDEX_NONE ? Over : Choice.Next;
        }
    };
    Model.IsTerminal = [&Problem, Over](const McpModelCheck::FState& State)
    {
        return State.Loc == Over || (State.Loc >= 0 && State.Loc < Problem.Nodes.Num() && IsEnd(Problem.Nodes[State.Loc]));
    };
    const McpModelCheck::FResult Checked = McpModelCheck::Check(Model);
    if (!Checked.Error.IsEmpty())
    {
        Result.Error = Checked.Error;
        return Result;
    }
    Result.bExhausted = Checked.bExhausted;
    Result.States = Checked.States;
    Result.Unreached = Checked.Unvisited;
    Result.DeadEnds = Checked.Deadlocks;
    if (Checked.Deadlocks > 0)
    {
        Result.DeadEnd = Steps(Checked.Deadlock, ByLabel);
        Result.DeadEndNode = Checked.Deadlock.States.Last().Loc;
    }
    Result.bTrap = Checked.bLivelock;
    if (Checked.bLivelock)
    {
        Result.Trap = Steps(Checked.Livelock, ByLabel);
    }
    for (int32 Node = 0; Node < NumNodes; ++Node)
    {
        if (IsEnd(Problem.Nodes[Node]))
        {
            (Checked.bExhausted && Result.Unreached.Contains(Node) ? Result.UnreachedEndings : Result.Endings).Add(Node);
        }
    }
    if (!Checked.bExhausted)
    {
        Result.Endings.Reset(); // not proven either way past the cut
    }
    return Result;
}
} // namespace McpDialogueGraph
