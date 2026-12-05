// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/StateTree/McpStateTreeGraph.h"

#include "Domains/AI/StateTree/McpStateTreeSearch.h"
#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

namespace McpStateTreeGraph
{
namespace
{
FString PathName(const FSearch& Search, int32 Loc)
{
    switch (Loc)
    {
    case LocSucceeded: return TEXT("the tree stops (succeeded)");
    case LocFailed: return TEXT("the tree stops (failed)");
    case LocNoSelection: return TEXT("the tree stops (nothing under the root could be selected)");
    case LocBefore: return TEXT("not started");
    default: break;
    }
    TArray<FString> Names;
    for (const int32 State : Search.Paths[Loc])
    {
        Names.Add(Search.Node(State).Name);
    }
    return FString::Join(Names, TEXT("/"));
}

FString TargetName(const FSearch& Search, const FTransition& Rule)
{
    switch (Rule.Target)
    {
    case ETarget::Succeeded: return TEXT("Succeeded");
    case ETarget::Failed: return TEXT("Failed");
    case ETarget::State: return Search.Problem.Nodes.IsValidIndex(Rule.State) ? Search.Node(Rule.State).Name : TEXT("(missing state)");
    case ETarget::Parent: return TEXT("parent");
    case ETarget::Next: return TEXT("next state");
    case ETarget::NextSelectable: return TEXT("next selectable state");
    case ETarget::NextParent: return TEXT("parent's next state");
    case ETarget::NextSelectableParent: return TEXT("parent's next selectable state");
    default: return TEXT("none");
    }
}

FString TriggerName(uint8 Trigger)
{
    return Trigger & TriggerTick ? TEXT("on tick") : Trigger & TriggerEvent ? TEXT("on event") : Trigger & TriggerDelegate ? TEXT("on delegate")
         : Trigger == TriggerSucceeded ? TEXT("on succeeded") : Trigger == TriggerFailed ? TEXT("on failed") : TEXT("on completed");
}

// Each move of a trace in words: what happened, then where the tree is.
TArray<FString> Play(const FSearch& Search, const McpModelCheck::FTrace& Trace)
{
    TArray<FString> Steps;
    for (int32 Step = 0; Step < Trace.Labels.Num(); ++Step)
    {
        const int32 Label = Trace.Labels[Step];
        const int32 From = Trace.States[Step].Loc;
        const FString Where = PathName(Search, Trace.States[Step + 1].Loc);
        if (Label == LabelStart)
        {
            Steps.Add(FString::Printf(TEXT("start -> %s"), *Where));
            continue;
        }
        const int32 Ref = Label / 3;
        const int32 Kind = Label % 3;
        const FString Leaf = From >= 0 ? Search.Node(Search.Paths[From].Last()).Name : FString();
        const FString Ended = Kind == 0 ? FString() : FString::Printf(TEXT("%s %s, "), *Leaf, Kind == 1 ? TEXT("succeeds") : TEXT("fails"));
        if (Ref >= Search.Refs.Num())
        {
            Steps.Add(FString::Printf(TEXT("%sno completion transition applies, back to the root -> %s"), *Ended, *Where));
            continue;
        }
        const FTransition& Rule = Search.Transition(Ref);
        Steps.Add(FString::Printf(TEXT("%s%s transitions %s to %s -> %s"), *Ended, *Search.Node(Search.Refs[Ref].Node).Name,
                                  *TriggerName(Rule.Trigger), *TargetName(Search, Rule), *Where));
    }
    return Steps;
}
} // namespace

FResult Check(const FProblem& Problem)
{
    FResult Result;
    if (!Problem.Nodes.IsValidIndex(Problem.Root))
    {
        Result.Error = TEXT("the tree has no root state");
        return Result;
    }
    for (const FNode& Node : Problem.Nodes)
    {
        const bool bLinks = Node.Link == INDEX_NONE || Problem.Nodes.IsValidIndex(Node.Link);
        const bool bParents = Node.Parent == INDEX_NONE || Problem.Nodes.IsValidIndex(Node.Parent);
        const bool bChildren = !Node.Children.ContainsByPredicate([&Problem](int32 C) { return !Problem.Nodes.IsValidIndex(C); });
        if (!bLinks || !bParents || !bChildren)
        {
            Result.Error = FString::Printf(TEXT("state %s names a state out of range"), *Node.Name);
            return Result;
        }
    }

    FSearch Search(Problem);
    TArray<int32> Start;
    Search.RootSelect(Start);
    McpModelCheck::FModel Model;
    Model.Initial.Loc = LocBefore;
    Model.MaxStates = Problem.MaxStates;
    Model.Successors = [&Search](const McpModelCheck::FState& State, TArray<McpModelCheck::FMove>& Out)
    {
        TArray<TPair<int32, int32>> Moves;
        Search.Successors(State.Loc, Moves);
        for (const TPair<int32, int32>& Move : Moves)
        {
            McpModelCheck::FMove& Next = Out.AddDefaulted_GetRef();
            Next.Label = Move.Value;
            Next.To.Loc = Move.Key;
            Search.Emitted.Add(Move.Key);
        }
    };
    Model.IsTerminal = [](const McpModelCheck::FState& State) { return State.Loc < 0 && State.Loc != LocBefore; };
    Model.Goals.Add([](const McpModelCheck::FState& State) { return State.Loc == LocSucceeded || State.Loc == LocFailed; });
    Model.Goals.Add([](const McpModelCheck::FState& State) { return State.Loc == LocNoSelection; });
    Model.Goals.Add([&Start](const McpModelCheck::FState& State) { return State.Loc < 0 || Start.Contains(State.Loc); });
    const McpModelCheck::FResult Checked = McpModelCheck::Check(Model);
    if (!Checked.Error.IsEmpty())
    {
        Result.Error = Checked.Error;
        return Result;
    }

    Result.bExhausted = Checked.bExhausted;
    Result.States = Checked.States;
    Result.bTooDeep = Search.bTooDeep;
    Result.bFinishes = Checked.Goals[0].bReachable;
    Result.FinishPlay = Play(Search, Checked.Goals[0].Witness);
    Result.bSelectionStop = Checked.Goals[1].bReachable;
    Result.SelectionStopPlay = Play(Search, Checked.Goals[1].Witness);
    Result.bSink = Checked.Goals[2].bSoftLock;
    if (Result.bSink)
    {
        Result.SinkPlay = Play(Search, Checked.Goals[2].SoftLock);
        const int32 Loc = Checked.Goals[2].SoftLock.States.Last().Loc;
        Result.SinkStates = Loc >= 0 ? Search.Paths[Loc] : TArray<int32>();
    }
    if (!Checked.bExhausted)
    {
        return Result; // what was not searched could reach any state or take any transition
    }
    TBitArray<> Active(false, Problem.Nodes.Num());
    for (const int32 Loc : Search.Emitted)
    {
        for (const int32 State : Loc >= 0 ? Search.Paths[Loc] : TArray<int32>())
        {
            Active[State] = true;
        }
    }
    for (int32 State = 0; State < Problem.Nodes.Num(); ++State)
    {
        if (!Active[State] && Problem.Nodes[State].bEnabled)
        {
            Result.Unreached.Add(State);
        }
    }
    for (int32 Ref = 0; Ref < Search.Refs.Num(); ++Ref)
    {
        const FTransitionRef& At = Search.Refs[Ref];
        if (Active[At.Node] && Search.Transition(Ref).bEnabled && !Search.Taken.Contains(Ref))
        {
            Result.Dead.Add(At);
        }
    }
    return Result;
}
} // namespace McpStateTreeGraph
