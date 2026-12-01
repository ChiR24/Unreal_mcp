// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Quests/McpQuestGraph.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"

namespace McpQuestGraph
{
FResult Check(const FProblem& Problem)
{
    FResult Result;
    const int32 NumFacts = Problem.Facts.Num();
    // Bit layout: the problem's facts, then one done mark per quest that is not repeatable.
    TArray<int32> DoneBit;
    int32 Next = NumFacts;
    for (const FQuest& Quest : Problem.Quests)
    {
        DoneBit.Add(Quest.bRepeatable ? INDEX_NONE : Next++);
    }
    if (Next > McpModelCheck::MaxBits)
    {
        Result.Error = FString::Printf(TEXT("%d facts and done marks; at most %d"), Next, McpModelCheck::MaxBits);
        return Result;
    }
    auto InRange = [NumFacts](const TArray<int32>& Facts) { return Algo::AllOf(Facts, [NumFacts](int32 F) { return F >= 0 && F < NumFacts; }); };
    for (const FQuest& Quest : Problem.Quests)
    {
        if (!InRange(Quest.Requires) || !InRange(Quest.Forbids) || !InRange(Quest.Grants) || !InRange(Quest.Revokes))
        {
            Result.Error = FString::Printf(TEXT("quest %s names a fact out of range"), *Quest.Name);
            return Result;
        }
    }
    if (!InRange(Problem.Start))
    {
        Result.Error = TEXT("a starting fact is out of range");
        return Result;
    }

    McpModelCheck::FModel Model;
    for (const int32 Fact : Problem.Start)
    {
        Model.Initial.Set(Fact);
    }
    Model.MaxStates = Problem.MaxStates;
    Model.Successors = [&Problem, &DoneBit](const McpModelCheck::FState& State, TArray<McpModelCheck::FMove>& Out)
    {
        for (int32 Index = 0; Index < Problem.Quests.Num(); ++Index)
        {
            const FQuest& Quest = Problem.Quests[Index];
            const bool bOpen = (DoneBit[Index] == INDEX_NONE || !State.Has(DoneBit[Index])) &&
                               Algo::AllOf(Quest.Requires, [&State](int32 F) { return State.Has(F); }) &&
                               !Algo::AnyOf(Quest.Forbids, [&State](int32 F) { return State.Has(F); });
            if (!bOpen)
            {
                continue;
            }
            McpModelCheck::FMove& Move = Out.AddDefaulted_GetRef();
            Move.Label = Index;
            Move.To = State;
            for (const int32 F : Quest.Revokes)
            {
                Move.To.Set(F, false);
            }
            for (const int32 F : Quest.Grants)
            {
                Move.To.Set(F);
            }
            if (DoneBit[Index] != INDEX_NONE)
            {
                Move.To.Set(DoneBit[Index]);
            }
            if (Move.To == State)
            {
                Out.Pop(); // a repeatable quest that changes nothing is no move
            }
        }
    };
    // Ending is always allowed: the game stopping is not a deadlock; what matters is what stays finishable.
    Model.IsTerminal = [](const McpModelCheck::FState&) { return true; };
    // A quest's goal: done (or, for a repeatable one, open to take).
    for (int32 Index = 0; Index < Problem.Quests.Num(); ++Index)
    {
        const int32 Bit = DoneBit[Index];
        const FQuest* Quest = &Problem.Quests[Index];
        Model.Goals.Add([Bit, Quest](const McpModelCheck::FState& State)
        {
            if (Bit != INDEX_NONE)
            {
                return State.Has(Bit);
            }
            return Algo::AllOf(Quest->Requires, [&State](int32 F) { return State.Has(F); }) &&
                   !Algo::AnyOf(Quest->Forbids, [&State](int32 F) { return State.Has(F); });
        });
    }
    const McpModelCheck::FResult Checked = McpModelCheck::Check(Model);
    if (!Checked.Error.IsEmpty())
    {
        Result.Error = Checked.Error;
        return Result;
    }
    Result.bExhausted = Checked.bExhausted;
    Result.States = Checked.States;
    Result.Quests.SetNum(Problem.Quests.Num());
    for (int32 Goal = 0; Goal < Problem.Quests.Num(); ++Goal)
    {
        FQuestResult& Out = Result.Quests[Goal];
        Out.bReachable = Checked.Goals[Goal].bReachable;
        Out.Witness = Checked.Goals[Goal].Witness.Labels;
        Out.bSoftLock = Checked.Goals[Goal].bSoftLock;
        Out.SoftLock = Checked.Goals[Goal].SoftLock.Labels;
    }
    return Result;
}
} // namespace McpQuestGraph
