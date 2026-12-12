// Copyright (c) 2025 EngineWire Contributors
//
// One stratum brought up to date after its inputs changed (McpDatalog.h), by Delete and Rederive:
//   1. over-delete: what a rule derived, in the relations as they were, from a fact that went (or with a negated fact
//      that came), and what that derived in turn inside the stratum, is taken out;
//   2. rederive: each fact taken out that a rule still derives in one step from what is left is put back;
//   3. insert: what the facts that came (or the negated facts that went) and the facts put back derive is added,
//      propagated semi-naively inside the stratum;
// and the stratum's net change is noted (Plus, Minus) for the strata above it. Every set a fact goes into or out of
// (Now, the deltas, Gone, Added, Plus and Minus) spends its hashing (Insert, Erase), and each round its making.

#include "Foundation/Datalog/McpDatalog.h"

namespace McpDatalog
{
void FEngine::Update(int32 Stratum, FChanges& Changes)
{
	AggMemo[0].Reset();
	AggMemo[1].Reset();
	const TArray<int32>& Mine = Strata[Stratum];
	const auto Lower = [this, Stratum](const FLiteral& Literal)
	{
		return Literal.Kind == FLiteral::EKind::Atom && Rels[Literal.Rel].Stratum != Stratum;
	};
	const auto Same = [this, Stratum](const FLiteral& Literal)
	{
		return Literal.Kind == FLiteral::EKind::Atom && !Literal.bNegated && Rels[Literal.Rel].Stratum == Stratum;
	};
	TArray<TPair<int32, FTuple>> Pending;
	const auto Gather = [&Pending](int32 Rel) { return [&Pending, Rel](const FTuple& Tuple) { Pending.Add({Rel, Tuple}); return true; }; };

	// 1. Over-delete, reading the relations as they were.
	TMap<int32, FRelation> Gone, Frontier;
	const auto Suspect = [&](TMap<int32, FRelation>& Into)
	{
		for (const TPair<int32, FTuple>& Each : Pending)
		{
			if (Now[Each.Key].Contains(Each.Value) && Insert(Gone.FindOrAdd(Each.Key), Each.Value))
			{
				Insert(Into.FindOrAdd(Each.Key), Each.Value);
			}
		}
		Pending.Reset();
	};
	for (const int32 Index : Mine)
	{
		const FRule& Rule = Rules[Index];
		for (int32 At = 0; At < Rule.Body.Num(); ++At)
		{
			const FLiteral& Literal = Rule.Body[At];
			FRelation* Delta = Lower(Literal) ? &(Literal.bNegated ? Plus[Literal.Rel] : Minus[Literal.Rel]) : nullptr;
			if (Delta && Delta->Num() > 0)
			{
				Join(Rule, At, Delta, EView::Before, nullptr, Gather(Rule.Head.Rel));
				Suspect(Frontier);
			}
		}
	}
	// An aggregate whose inputs changed: the groups they fall in, each taken out as it was derived and derived again below.
	TMap<int32, TSet<TArray<int32>>> Regroup; // rule -> group bindings (an empty one: the whole rule)
	for (const int32 Index : Mine)
	{
		const FRule& Rule = Rules[Index];
		for (const FAggregate& Agg : Rule.Aggregates)
		{
			TSet<TArray<int32>> Groups;
			ChangedGroups(Rule, Agg, Groups);
			if (Groups.Num() == 0)
			{
				continue;
			}
			TSet<TArray<int32>>& Keys = Regroup.FindOrAdd(Index);
			for (const TArray<int32>& Group : Groups)
			{
				// Bound as the aggregate's group variables (Group holds their values in Agg.Group's order).
				TArray<int32> Pairs;
				for (int32 At = 0; At < Group.Num(); ++At)
				{
					Pairs.Add(Agg.Group[At]);
					Pairs.Add(Group[At]);
				}
				Spend(InsertSteps);
				Keys.Add(Pairs);
			}
		}
	}
	const auto Fixed = [](const TArray<int32>& Pairs)
	{
		TArray<FBound> Out;
		for (int32 At = 0; At + 1 < Pairs.Num(); At += 2)
		{
			Out.Add({Pairs[At], Pairs[At + 1]});
		}
		return Out;
	};
	for (const TPair<int32, TSet<TArray<int32>>>& Each : Regroup)
	{
		for (const TArray<int32>& Pairs : Each.Value)
		{
			const TArray<FBound> Bound = Fixed(Pairs);
			Join(Rules[Each.Key], INDEX_NONE, nullptr, EView::Before, nullptr, Gather(Rules[Each.Key].Head.Rel), Bound);
			Suspect(Frontier);
		}
	}
	while (Frontier.Num() > 0 && Spend(RoundSteps))
	{
		TMap<int32, FRelation> Next;
		for (const int32 Index : Mine)
		{
			const FRule& Rule = Rules[Index];
			for (int32 At = 0; At < Rule.Body.Num() && Spend(1); ++At)
			{
				FRelation* Delta = Same(Rule.Body[At]) ? Frontier.Find(Rule.Body[At].Rel) : nullptr;
				if (Delta)
				{
					Join(Rule, At, Delta, EView::Before, nullptr, Gather(Rule.Head.Rel));
					Suspect(Next);
				}
			}
		}
		Frontier = MoveTemp(Next);
	}
	for (const TPair<int32, FRelation>& Each : Gone)
	{
		for (const FTuple& Tuple : Each.Value.All)
		{
			Erase(Now[Each.Key], Tuple);
		}
		Changes.Overdeleted += Each.Value.Num();
	}

	// 2. Rederive: one step from what is left (the stratum without what went, the strata below as they are now).
	TArray<TPair<int32, FTuple>> Back;
	for (const TPair<int32, FRelation>& Each : Gone)
	{
		for (const FTuple& Tuple : Each.Value.All)
		{
			bool bFound = false;
			for (const int32 Index : Mine)
			{
				if (Spend(1) && Rules[Index].Head.Rel == Each.Key && !bFound)
				{
					Join(Rules[Index], INDEX_NONE, nullptr, EView::Now, &Tuple, [&bFound](const FTuple&) { bFound = true; return false; });
				}
			}
			if (bFound)
			{
				Back.Add({Each.Key, Tuple});
			}
		}
	}
	Frontier.Reset();
	for (const TPair<int32, FTuple>& Each : Back)
	{
		Insert(Now[Each.Key], Each.Value);
		Insert(Frontier.FindOrAdd(Each.Key), Each.Value);
	}
	Changes.Rederived += Back.Num();

	// 3. Insert what the new facts below (and the negated facts that went) derive, and propagate with what came back.
	TMap<int32, FRelation> Added;
	const auto Land = [&](TMap<int32, FRelation>& Into)
	{
		for (const TPair<int32, FTuple>& Each : Pending)
		{
			if (Insert(Now[Each.Key], Each.Value))
			{
				Insert(Added.FindOrAdd(Each.Key), Each.Value);
				Insert(Into.FindOrAdd(Each.Key), Each.Value);
			}
		}
		Pending.Reset();
	};
	for (const int32 Index : Mine)
	{
		const FRule& Rule = Rules[Index];
		for (int32 At = 0; At < Rule.Body.Num(); ++At)
		{
			const FLiteral& Literal = Rule.Body[At];
			FRelation* Delta = Lower(Literal) ? &(Literal.bNegated ? Minus[Literal.Rel] : Plus[Literal.Rel]) : nullptr;
			if (Delta && Delta->Num() > 0)
			{
				Join(Rule, At, Delta, EView::Now, nullptr, Gather(Rule.Head.Rel));
				Land(Frontier);
			}
		}
	}
	for (const TPair<int32, TSet<TArray<int32>>>& Each : Regroup)
	{
		for (const TArray<int32>& Pairs : Each.Value)
		{
			const TArray<FBound> Bound = Fixed(Pairs);
			Join(Rules[Each.Key], INDEX_NONE, nullptr, EView::Now, nullptr, Gather(Rules[Each.Key].Head.Rel), Bound);
			Land(Frontier);
		}
	}
	while (Frontier.Num() > 0 && Spend(RoundSteps))
	{
		TMap<int32, FRelation> Next;
		for (const int32 Index : Mine)
		{
			const FRule& Rule = Rules[Index];
			for (int32 At = 0; At < Rule.Body.Num() && Spend(1); ++At)
			{
				FRelation* Delta = Same(Rule.Body[At]) ? Frontier.Find(Rule.Body[At].Rel) : nullptr;
				if (Delta)
				{
					Join(Rule, At, Delta, EView::Now, nullptr, Gather(Rule.Head.Rel));
					Land(Next);
				}
			}
		}
		Frontier = MoveTemp(Next);
	}

	// 4. The stratum's net change, for the strata above.
	for (const TPair<int32, FRelation>& Each : Gone)
	{
		for (const FTuple& Tuple : Each.Value.All)
		{
			if (!Now[Each.Key].Contains(Tuple))
			{
				NoteRemove(Each.Key, Tuple);
			}
		}
	}
	for (const TPair<int32, FRelation>& Each : Added)
	{
		const FRelation* WasGone = Gone.Find(Each.Key);
		for (const FTuple& Tuple : Each.Value.All)
		{
			if (!WasGone || !WasGone->Contains(Tuple))
			{
				NoteAdd(Each.Key, Tuple);
			}
		}
	}
}
} // namespace McpDatalog
