// Copyright (c) 2025 EngineWire Contributors
//
// The groups of an aggregate that a change moves (McpDatalog.h): Update takes out and derives again only those. And
// the profile of the rules evaluated, when profiling is on.

#include "Foundation/Datalog/McpDatalog.h"

namespace McpDatalog
{
void FEngine::ChangedGroups(const FRule& Rule, const FAggregate& Agg, TSet<TArray<int32>>& Out)
{
	for (int32 At = 0; At < Agg.Body.Num(); ++At)
	{
		const FLiteral& Literal = Agg.Body[At];
		if (Literal.Kind != FLiteral::EKind::Atom)
		{
			continue;
		}
		// A fact that went (or, under a negation, came) moved the solutions that held before; one that came (or, under a
		// negation, went) moves the solutions that hold now. Each is matched as the literal itself, the rest of the
		// body read in that view, and its group variables' values kept.
		for (const bool bWent : {true, false})
		{
			FRelation& Delta = bWent != Literal.bNegated ? Minus[Literal.Rel] : Plus[Literal.Rel];
			if (Delta.Num() == 0)
			{
				continue;
			}
			bool bUnsafe = false;
			Spend(JoinSteps); // a join planned and begun
			const TArray<int32> Order = Plan(Rule, Agg.Body, At, TBitArray<>(false, Rule.Vars), bUnsafe);
			if (bUnsafe || Agg.Group.Num() == 0)
			{
				Out.Add(TArray<int32>()); // the groups cannot be told apart from here: the whole rule
				return;
			}
			FBinding Binding;
			Binding.Init(INDEX_NONE, Rule.Vars);
			bool bWhole = false;
			Step(Rule, Agg.Body, Order, 0, At, &Delta, bWent ? EView::Before : EView::Now, Binding, [&]()
			{
				TArray<int32> Group;
				for (const int32 Var : Agg.Group)
				{
					if (Binding[Var] == INDEX_NONE)
					{
						bWhole = true;
						return false;
					}
					Group.Add(Binding[Var]);
				}
				Out.Add(MoveTemp(Group));
				return Spend(InsertSteps);
			});
			if (bWhole)
			{
				Out.Reset();
				Out.Add(TArray<int32>());
				return;
			}
		}
	}
}

TArray<FEngine::FRuleProfile> FEngine::Profile() const
{
	TArray<FRuleProfile> Out;
	for (int32 Index = 0; Index < RuleSeconds.Num(); ++Index)
	{
		FRuleProfile& Row = Out.AddDefaulted_GetRef();
		Row.Line = Rules[Index].Line;
		Row.Head = Rels[Rules[Index].Head.Rel].Name;
		Row.Seconds = RuleSeconds[Index];
		Row.Emitted = RuleEmitted[Index];
	}
	return Out;
}
} // namespace McpDatalog
