// Copyright (c) 2025 EngineWire Contributors
//
// Planning a rule (McpDatalog.h): the order its body runs in, and the checks a program passes before it is evaluated
// (each literal can run, each head variable is bound, each aggregate's group is known). Planning is spent as evaluation
// is (McpDatalogBudget.cpp): a plan looks at every literal again after each it places, and a rule has one for each of its
// literals, so the time of a long body is its length's cube and more.

#include "Foundation/Datalog/McpDatalog.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog
{
TArray<int32> FEngine::Plan(const FRule& Rule, const TArray<FLiteral>& Body, int32 At, TBitArray<> Bound, bool& bUnsafe) const
{
	bUnsafe = false;
	TArray<int32> Order;
	TBitArray<> Done(false, Body.Num());
	auto BindAll = [&Bound](const TArray<int32>& Vars) { for (const int32 Var : Vars) Bound[Var] = true; };
	if (At != INDEX_NONE)
	{
		Order.Add(At);
		Done[At] = true;
		// The delta's literal is matched positively against the delta, negated or not: it binds its variables.
		for (const FTerm& Term : Body[At].Args)
		{
			if (Term.Kind == FTerm::EKind::Var) Bound[Term.Id] = true;
		}
	}
	for (;;)
	{
		// Every literal other than a positive atom, as soon as it can run.
		for (bool bMore = true; bMore;)
		{
			bMore = false;
			for (int32 Index = 0; Index < Body.Num(); ++Index)
			{
				const FLiteral& Literal = Body[Index];
				const bool bSkip = Done[Index] || (Literal.Kind == FLiteral::EKind::Atom && !Literal.bNegated);
				if (!Spend(bSkip ? 1 : PlanSteps))
				{
					bUnsafe = true;
					return Order;
				}
				if (bSkip)
				{
					continue;
				}
				TArray<int32> NeedVars, Binds;
				Builtin::Needs(Rule, Literal, Bound, NeedVars, Binds);
				if (NeedVars.ContainsByPredicate([&Bound](int32 Var) { return !Bound[Var]; }))
				{
					continue;
				}
				Order.Add(Index);
				Done[Index] = true;
				BindAll(Binds);
				bMore = true;
			}
		}
		// Then the next positive atom as written.
		int32 Next = INDEX_NONE;
		for (int32 Index = 0; Index < Body.Num() && Next == INDEX_NONE; ++Index)
		{
			if (!Done[Index] && Body[Index].Kind == FLiteral::EKind::Atom && !Body[Index].bNegated)
			{
				Next = Index;
			}
		}
		if (Next == INDEX_NONE)
		{
			break;
		}
		Order.Add(Next);
		Done[Next] = true;
		TArray<int32> NeedVars, Binds;
		Builtin::Needs(Rule, Body[Next], Bound, NeedVars, Binds);
		BindAll(Binds);
	}
	bUnsafe = Order.Num() != Body.Num();
	return Order;
}

const TArray<int32>& FEngine::PlanFor(const FRule& Rule, int32 At, const TBitArray<>& Bound, bool& bUnsafe)
{
	TArray<int32> Key;
	Key.Add(int32(&Rule - Rules.GetData()));
	Key.Add(At);
	for (TConstSetBitIterator<> It(Bound); It; ++It)
	{
		Key.Add(It.GetIndex());
	}
	if (const TPair<bool, TArray<int32>>* Known = PlanCache.Find(Key))
	{
		bUnsafe = Known->Key;
		return Known->Value;
	}
	TArray<int32> Order = Plan(Rule, Rule.Body, At, Bound, bUnsafe);
	return PlanCache.Add(MoveTemp(Key), TPair<bool, TArray<int32>>(bUnsafe, MoveTemp(Order))).Value;
}

FString FEngine::Prepare()
{
	// Each operator's text resolved to its code, once.
	for (FRule& Rule : Rules)
	{
		for (FExpr& Expr : Rule.Exprs)
		{
			Expr.Code = Expr.Kind == FExpr::EKind::Binary || Expr.Kind == FExpr::EKind::Call ? Builtin::CodeOf(Expr.Op) : EOp::None;
		}
		const auto Code = [](TArray<FLiteral>& Body) { for (FLiteral& L : Body) L.Code = L.Kind == FLiteral::EKind::Compare ? Builtin::CodeOf(L.Op) : EOp::None; };
		Code(Rule.Body);
		for (FAggregate& Agg : Rule.Aggregates)
		{
			Agg.Code = Builtin::CodeOf(Agg.Op);
			Code(Agg.Body);
		}
		RangeHints(Rule);
		const FString BadPattern = CheckPatterns(Rule);
		if (!BadPattern.IsEmpty())
		{
			return BadPattern;
		}
	}
	for (FRule& Rule : Rules)
	{
		const FString Name = Rels[Rule.Head.Rel].Name;
		const auto TooLong = [this, &Rule, &Name]()
		{
			return FString::Printf(TEXT("line %d: the rule for %s is too long to plan (%s): derive parts of its body into relations of their own."), Rule.Line, *Name, *StopWhy);
		};
		// Each aggregate's body, with the variables it shares with the rest of the rule (its groups) bound.
		TArray<int32> Outside;
		const auto Collect = [&Rule](const FLiteral& Literal, TArray<int32>& Out)
		{
			for (const FTerm& Term : Literal.Args)
			{
				if (Term.Kind == FTerm::EKind::Var) Out.AddUnique(Term.Id);
				if (Term.Kind == FTerm::EKind::Expr) Builtin::ExprVars(Rule, Term.Id, Out);
			}
			if (Literal.Kind == FLiteral::EKind::Compare)
			{
				Builtin::ExprVars(Rule, Literal.Left, Out);
				Builtin::ExprVars(Rule, Literal.Right, Out);
			}
			if (Literal.Kind == FLiteral::EKind::Aggregate)
			{
				Out.AddUnique(Rule.Aggregates[Literal.Agg].Result);
			}
		};
		Collect(Rule.Head, Outside);
		for (const FLiteral& Literal : Rule.Body)
		{
			Collect(Literal, Outside);
		}
		for (FAggregate& Agg : Rule.Aggregates)
		{
			TArray<int32> Inner;
			for (const FLiteral& Literal : Agg.Body)
			{
				Collect(Literal, Inner);
			}
			if (Agg.Target != INDEX_NONE)
			{
				Builtin::ExprVars(Rule, Agg.Target, Inner);
			}
			Agg.Group.Reset();
			for (const int32 Var : Inner)
			{
				if (Outside.Contains(Var) && Var != Agg.Result)
				{
					Agg.Group.Add(Var);
				}
			}
			TBitArray<> Bound(false, Rule.Vars);
			for (const int32 Var : Agg.Group) Bound[Var] = true;
			bool bUnsafe = false;
			Agg.Plan = Plan(Rule, Agg.Body, INDEX_NONE, Bound, bUnsafe);
			if (!StopWhy.IsEmpty())
			{
				return TooLong();
			}
			if (bUnsafe)
			{
				return FString::Printf(TEXT("line %d: an aggregate in the rule for %s is unsafe: each variable of a negation or a comparison in it must be bound by an atom of its body."),
					Rule.Line, *Name);
			}
			TBitArray<> After = Bound;
			for (const int32 Index : Agg.Plan)
			{
				TArray<int32> NeedVars, Binds;
				Builtin::Needs(Rule, Agg.Body[Index], After, NeedVars, Binds);
				for (const int32 Var : Binds) After[Var] = true;
			}
			TArray<int32> TargetVars;
			if (Agg.Target != INDEX_NONE)
			{
				Builtin::ExprVars(Rule, Agg.Target, TargetVars);
			}
			if (TargetVars.ContainsByPredicate([&After](int32 Var) { return !After[Var]; }))
			{
				return FString::Printf(TEXT("line %d: the value an aggregate in the rule for %s takes is not bound by its body."), Rule.Line, *Name);
			}
		}
		// The body as a whole, from scratch: every literal can run, and the head's variables end bound.
		bool bUnsafe = false;
		const TArray<int32> Order = Plan(Rule, Rule.Body, INDEX_NONE, TBitArray<>(false, Rule.Vars), bUnsafe);
		if (!StopWhy.IsEmpty())
		{
			return TooLong();
		}
		TBitArray<> After(false, Rule.Vars);
		for (const int32 Index : Order)
		{
			TArray<int32> NeedVars, Binds;
			Builtin::Needs(Rule, Rule.Body[Index], After, NeedVars, Binds);
			for (const int32 Var : Binds) After[Var] = true;
		}
		TArray<int32> HeadVars;
		Collect(Rule.Head, HeadVars);
		if (bUnsafe || HeadVars.ContainsByPredicate([&After](int32 Var) { return !After[Var]; }))
		{
			return FString::Printf(TEXT("line %d: the rule for %s is unsafe: each variable of its head, of a negation and of a comparison must be bound by an atom of its body (or by an assignment from bound ones)."),
				Rule.Line, *Name);
		}
		Rule.DeltaPlans.Reset();
		Rule.DeltaPlans.Add(Order);
		for (int32 At = 0; At < Rule.Body.Num(); ++At)
		{
			Rule.DeltaPlans.Add(Plan(Rule, Rule.Body, At, TBitArray<>(false, Rule.Vars), bUnsafe));
			if (!StopWhy.IsEmpty())
			{
				return TooLong();
			}
		}
	}
	return FString();
}
} // namespace McpDatalog
