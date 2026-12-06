// Copyright (c) 2025 EngineWire Contributors
//
// McpStateTreeGraph's selection: which active paths entering a state can lead to, and whether it can fail.

#include "Domains/AI/StateTree/McpStateTreeSearch.h"

#include "Algo/AnyOf.h"

namespace McpStateTreeGraph
{
namespace
{
void Merge(TArray<int32>& Into, const TArray<int32>& From)
{
    for (const int32 Loc : From)
    {
        Into.AddUnique(Loc);
    }
}
} // namespace

void Arbitrate(TArray<FCandidate>& Candidates)
{
    TArray<FCandidate> Possible;
    for (int32 Index = 0; Index < Candidates.Num(); ++Index)
    {
        bool bShadowed = Candidates[Index].Locs.Num() == 0;
        for (int32 Other = 0; Other < Candidates.Num() && !bShadowed; ++Other)
        {
            const FCandidate& Rival = Candidates[Other];
            bShadowed = Rival.bCertain && Other != Index &&
                        (Other < Index ? Rival.Priority >= Candidates[Index].Priority : Rival.Priority > Candidates[Index].Priority);
        }
        if (!bShadowed)
        {
            Possible.Add(MoveTemp(Candidates[Index]));
        }
    }
    Candidates = MoveTemp(Possible);
}

bool FSearch::Expand(const TArray<int32>& Prefix, int32 State, TArray<int32>& Out)
{
    const FNode& Here = Node(State);
    if (Prefix.Num() >= MaxSearchDepth)
    {
        bTooDeep = true;
        return true;
    }
    if (!Here.bEnabled)
    {
        return true;
    }
    TArray<int32> Path = Prefix;
    Path.Add(State);
    if (Here.Link != INDEX_NONE)
    {
        return Expand(Path, Here.Link, Out) || Here.bConditional;
    }
    const bool bLeaf = Here.bExternal || Here.Select == ESelect::Enter ||
                       (Here.Children.Num() == 0 && Here.Select != ESelect::None && Here.Select != ESelect::FollowTransitions);
    if (bLeaf)
    {
        Out.AddUnique(Intern(Path));
        return Here.bConditional;
    }
    if (Here.Select == ESelect::None)
    {
        return true;
    }
    if (Here.Select == ESelect::FollowTransitions)
    {
        if (Following.Contains(State))
        {
            return true;
        }
        Following.Push(State);
        TArray<FCandidate> Candidates;
        for (int32 Index = 0; Index < Here.Transitions.Num(); ++Index)
        {
            const FTransition& Rule = Here.Transitions[Index];
            const bool bFollowed = Rule.bEnabled && !Rule.bDelayed && !(Rule.Trigger & (TriggerSucceeded | TriggerFailed)) &&
                                   Rule.Target != ETarget::None && Rule.Target != ETarget::Succeeded && Rule.Target != ETarget::Failed;
            if (bFollowed)
            {
                FCandidate& Candidate = Candidates.AddDefaulted_GetRef();
                Candidate.Ref = FirstRef[State] + Index;
                Candidate.Priority = Rule.Priority;
                Candidate.bCertain = !Resolve(Path, Path.Num() - 1, Candidate.Ref, Candidate.Locs) && !Rule.bConditional && Rule.Trigger == TriggerTick;
            }
        }
        Following.Pop();
        Arbitrate(Candidates);
        for (const FCandidate& Candidate : Candidates)
        {
            if (Candidate.Locs.Num() > 0)
            {
                Taken.Add(Candidate.Ref); // as in Complete: a target that never selects is no transition taken
            }
            Merge(Out, Candidate.Locs);
        }
        return Here.bConditional || !Algo::AnyOf(Candidates, [](const FCandidate& C) { return C.bCertain; });
    }
    bool bAllFail = true;
    bool bAnyFail = false;
    for (const int32 Child : Here.Children)
    {
        if (Node(Child).bSubtree)
        {
            continue; // run only where a linked state names it
        }
        const bool bFails = Expand(Path, Child, Out);
        bAllFail &= bFails;
        bAnyFail |= bFails;
        if (!bFails && Here.Select == ESelect::InOrder)
        {
            break; // the children after it are never tried
        }
    }
    return Here.bConditional || (Here.Select == ESelect::PickOne ? bAnyFail : bAllFail);
}

bool FSearch::SelectTo(const TArray<int32>& Active, int32 State, TArray<int32>& Out)
{
    auto IsUnder = [this](int32 Inner, int32 Outer)
    {
        for (int32 At = Inner; At != INDEX_NONE; At = Node(At).Parent)
        {
            if (At == Outer)
            {
                return true;
            }
        }
        return false;
    };
    // The frame the target is in: the deepest linked state whose subtree holds it, else the root frame.
    TArray<int32> Prefix;
    int32 Top = State;
    while (Node(Top).Parent != INDEX_NONE)
    {
        Top = Node(Top).Parent;
    }
    for (int32 At = Active.Num() - 1; At >= 0; --At)
    {
        const int32 Link = Node(Active[At]).Link;
        if (Link != INDEX_NONE && IsUnder(State, Link))
        {
            Prefix.Append(Active.GetData(), At + 1);
            Top = Link;
            break;
        }
    }
    TArray<int32> Chain;
    for (int32 At = Node(State).Parent; At != INDEX_NONE && IsUnder(At, Top); At = Node(At).Parent)
    {
        Chain.Insert(At, 0);
    }
    bool bCanFail = false;
    for (const int32 Ancestor : Chain)
    {
        if (!Node(Ancestor).bEnabled)
        {
            return true;
        }
        bCanFail |= Node(Ancestor).bConditional && Node(Ancestor).bCheckOnChildTarget && !Active.Contains(Ancestor);
        Prefix.Add(Ancestor);
    }
    return Expand(Prefix, State, Out) || bCanFail;
}

} // namespace McpStateTreeGraph
