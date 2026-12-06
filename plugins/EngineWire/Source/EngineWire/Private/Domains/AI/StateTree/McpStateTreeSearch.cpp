// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/StateTree/McpStateTreeSearch.h"

#include "Algo/AnyOf.h"

namespace McpStateTreeGraph
{
FSearch::FSearch(const FProblem& InProblem) : Problem(InProblem)
{
    for (int32 NodeIndex = 0; NodeIndex < Problem.Nodes.Num(); ++NodeIndex)
    {
        FirstRef.Add(Refs.Num());
        for (int32 Index = 0; Index < Problem.Nodes[NodeIndex].Transitions.Num(); ++Index)
        {
            Refs.Add({NodeIndex, Index});
        }
    }
}

int32 FSearch::Intern(const TArray<int32>& Path)
{
    FString Key;
    for (const int32 State : Path)
    {
        Key.AppendInt(State);
        Key.AppendChar(TEXT(','));
    }
    if (const int32* Known = PathIds.Find(Key))
    {
        return *Known;
    }
    return PathIds.Add(Key, Paths.Add(Path));
}

bool FSearch::Resolve(const TArray<int32>& Active, int32 Owner, int32 Ref, TArray<int32>& Out)
{
    const FTransition& Rule = Transition(Ref);
    const int32 Source = Active[Owner];
    auto Sibling = [this](int32 Of, bool bAny, const TArray<int32>& Path, TArray<int32>& Into)
    {
        const int32 Parent = Of == INDEX_NONE ? INDEX_NONE : Node(Of).Parent;
        const TArray<int32> None;
        const TArray<int32>& Siblings = Parent == INDEX_NONE ? None : Node(Parent).Children;
        const int32 At = Siblings.Find(Of);
        bool bAllFail = true;
        for (int32 Next = At + 1; At != INDEX_NONE && Next < Siblings.Num(); ++Next)
        {
            bAllFail = SelectTo(Path, Siblings[Next], Into);
            if (!bAny || !bAllFail)
            {
                break;
            }
        }
        return bAllFail;
    };
    switch (Rule.Target)
    {
    case ETarget::Succeeded:
    case ETarget::Failed:
    {
        // The frame this state runs in completes: the tree stops, or the linked state that opened it completes.
        int32 Linked = Owner - 1;
        while (Linked >= 0 && Node(Active[Linked]).Link == INDEX_NONE)
        {
            --Linked;
        }
        if (Linked < 0)
        {
            Out.AddUnique(Rule.Target == ETarget::Succeeded ? LocSucceeded : LocFailed);
            return false;
        }
        TArray<FTaken> Completed;
        Complete(TArray<int32>(Active.GetData(), Linked + 1), Rule.Target == ETarget::Succeeded ? TriggerSucceeded : TriggerFailed, Completed);
        for (const FTaken& Step : Completed)
        {
            Out.AddUnique(Step.Loc);
        }
        return false;
    }
    case ETarget::State:
        return Problem.Nodes.IsValidIndex(Rule.State) ? SelectTo(Active, Rule.State, Out) : true;
    case ETarget::Parent:
        return Node(Source).Parent != INDEX_NONE ? SelectTo(Active, Node(Source).Parent, Out) : true;
    case ETarget::Next:
    case ETarget::NextSelectable:
        return Sibling(Source, Rule.Target == ETarget::NextSelectable, Active, Out);
    case ETarget::NextParent:
    case ETarget::NextSelectableParent:
        return Sibling(Node(Source).Parent, Rule.Target == ETarget::NextSelectableParent, Active, Out);
    default:
        return true;
    }
}

bool FSearch::RootSelect(TArray<int32>& Out)
{
    const bool bFails = Expand({}, Problem.Root, Out);
    if (bFails)
    {
        Out.AddUnique(LocNoSelection);
    }
    return bFails;
}

void FSearch::Complete(const TArray<int32>& Active, uint8 Outcome, TArray<FTaken>& Out)
{
    for (int32 Owner = Active.Num() - 1; Owner >= 0; --Owner)
    {
        const FNode& Here = Node(Active[Owner]);
        for (int32 Index = 0; Index < Here.Transitions.Num(); ++Index)
        {
            const FTransition& Rule = Here.Transitions[Index];
            if (!Rule.bEnabled || !(Rule.Trigger & Outcome))
            {
                continue;
            }
            const int32 Ref = FirstRef[Active[Owner]] + Index;
            TArray<int32> Locs;
            const bool bMayMiss = Resolve(Active, Owner, Ref, Locs) || Rule.bConditional;
            for (const int32 Loc : Locs)
            {
                Out.Add({Loc, Ref});
            }
            if (Locs.Num() > 0)
            {
                Taken.Add(Ref);
            }
            if (!bMayMiss)
            {
                return;
            }
        }
    }
    TArray<int32> Locs;
    RootSelect(Locs);
    for (const int32 Loc : Locs)
    {
        Out.Add({Loc, INDEX_NONE});
    }
}

void FSearch::Successors(int32 Loc, TArray<TPair<int32, int32>>& Out)
{
    if (Loc == LocBefore)
    {
        TArray<int32> Locs;
        RootSelect(Locs);
        for (const int32 To : Locs)
        {
            Out.Add({To, LabelStart});
        }
    }
    if (Loc < 0)
    {
        return;
    }
    const TArray<int32> Active = Paths[Loc];
    TArray<FCandidate> Candidates;
    for (int32 Owner = Active.Num() - 1; Owner >= 0; --Owner)
    {
        const FNode& Here = Node(Active[Owner]);
        for (int32 Index = 0; Index < Here.Transitions.Num(); ++Index)
        {
            const FTransition& Rule = Here.Transitions[Index];
            if (Rule.bEnabled && (Rule.Trigger & (TriggerTick | TriggerEvent | TriggerDelegate)))
            {
                FCandidate& Candidate = Candidates.AddDefaulted_GetRef();
                Candidate.Ref = FirstRef[Active[Owner]] + Index;
                Candidate.Priority = Rule.Priority;
                const bool bFails = Resolve(Active, Owner, Candidate.Ref, Candidate.Locs);
                Candidate.bCertain = !bFails && !Rule.bConditional && !Rule.bDelayed && Rule.Trigger == TriggerTick;
            }
        }
    }
    Arbitrate(Candidates);
    for (const FCandidate& Candidate : Candidates)
    {
        // Taken only where it leads somewhere: one whose target never selects changes nothing, and is reported dead.
        if (Candidate.Locs.Num() > 0)
        {
            Taken.Add(Candidate.Ref);
        }
        for (const int32 To : Candidate.Locs)
        {
            Out.AddUnique({To, Candidate.Ref * 3});
        }
    }
    if (Algo::AnyOf(Candidates, [](const FCandidate& C) { return C.bCertain; }))
    {
        return; // a tick transition always fires first: the state never gets to complete
    }
    const bool bTasks = Algo::AnyOf(Active, [this](int32 State) { return Node(State).bTasks || Node(State).bExternal; });
    for (const uint8 Outcome : {TriggerSucceeded, TriggerFailed})
    {
        if (Outcome == TriggerFailed && !bTasks)
        {
            break; // with no task to fail, the path succeeds at once
        }
        TArray<FTaken> Completed;
        Complete(Active, Outcome, Completed);
        for (const FTaken& Step : Completed)
        {
            const int32 Ref = Step.Ref == INDEX_NONE ? Refs.Num() : Step.Ref;
            Out.AddUnique({Step.Loc, Ref * 3 + (Outcome == TriggerSucceeded ? 1 : 2)});
        }
    }
}
} // namespace McpStateTreeGraph
