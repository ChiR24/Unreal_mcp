// Copyright (c) 2025 EngineWire Contributors
//
// Evaluating a program (McpDatalog.h): expressions, a rule's head, and semi-naive evaluation of a stratum from scratch
// (aggregates are McpDatalogAggregate.cpp). Plus and Minus hold each relation's net change during an Apply, so the
// relations as they were before it are Now without Plus, with Minus: over-deletion reads that view, rederivation and
// insertion read Now.

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog
{
bool FEngine::Eval(const FRule& Rule, int32 Expr, const FBinding& Binding, FValue& Out) const
{
	const FExpr& E = Rule.Exprs[Expr];
	switch (E.Kind)
	{
	case FExpr::EKind::Var:
		if (Binding[E.Id] == INDEX_NONE)
		{
			return false;
		}
		Out = Values[Binding[E.Id]];
		return true;
	case FExpr::EKind::Const:
		Out = Values[E.Id];
		return true;
	case FExpr::EKind::Negate:
	{
		// Each operator applied is a step (a long expression costs its length each time it is evaluated); false, as no
		// value, once the budget is spent.
		FValue Inner;
		if (!Spend(1) || !Eval(Rule, E.Args[0], Binding, Inner) || !Inner.IsNumeric())
		{
			return false;
		}
		Out = Inner.Type == EType::Number ? FValue::Number(-Inner.Int) : FValue::Float(-Inner.Real);
		return true;
	}
	case FExpr::EKind::Binary:
	{
		FValue ScratchA, ScratchB;
		const FValue* A = Spend(1) ? Ref(Rule, E.Args[0], Binding, ScratchA) : nullptr;
		const FValue* B = A ? Ref(Rule, E.Args[1], Binding, ScratchB) : nullptr;
		return B && Builtin::Arith(E.Code, *A, *B, Out);
	}
	case FExpr::EKind::Call:
	{
		TArray<FValue, TInlineAllocator<4>> Args;
		for (const int32 Arg : E.Args)
		{
			if (!Eval(Rule, Arg, Binding, Args.AddDefaulted_GetRef()))
			{
				return false;
			}
		}
		return Call(E, TArrayView<const FValue>(Args.GetData(), Args.Num()), Out); // the text it builds spent (McpDatalogBudget.cpp)
	}
	}
	return false;
}

const FValue* FEngine::Ref(const FRule& Rule, int32 Expr, const FBinding& Binding, FValue& Scratch) const
{
	const FExpr& E = Rule.Exprs[Expr];
	if (E.Kind == FExpr::EKind::Var)
	{
		return Binding[E.Id] == INDEX_NONE ? nullptr : &Values[Binding[E.Id]];
	}
	if (E.Kind == FExpr::EKind::Const)
	{
		return &Values[E.Id];
	}
	return Eval(Rule, Expr, Binding, Scratch) ? &Scratch : nullptr;
}

bool FEngine::EmitHead(const FRule& Rule, const FBinding& Binding, FTuple& Out)
{
	Out = FTuple();
	Out.N = uint8(Rule.Head.Args.Num());
	const TArray<EType>& Types = Rels[Rule.Head.Rel].Types;
	for (int32 Col = 0; Col < Out.N; ++Col)
	{
		const FTerm& Term = Rule.Head.Args[Col];
		int32 Id = Term.Kind == FTerm::EKind::Const ? Term.Id : Term.Kind == FTerm::EKind::Var ? Binding[Term.Id] : INDEX_NONE;
		if (Term.Kind == FTerm::EKind::Expr)
		{
			FValue Value;
			if (!Eval(Rule, Term.Id, Binding, Value) || !Spend(InsertSteps + Value.Text.Len() / TextChars))
			{
				return false;
			}
			Id = Intern(Value);
		}
		if (Id == INDEX_NONE)
		{
			return false;
		}
		// A number into a float column is that float (the type check allows only this conversion).
		if (Types.IsValidIndex(Col) && Types[Col] == EType::Float && Values[Id].Type == EType::Number)
		{
			Spend(InsertSteps);
			Id = Intern(FValue::Float(double(Values[Id].Int)));
		}
		Out.V[Col] = Id;
	}
	return true;
}

void FEngine::Evaluate(int32 Stratum)
{
	AggMemo[0].Reset();
	AggMemo[1].Reset();
	TMap<int32, FRelation> Frontier;
	TArray<TPair<int32, FTuple>> Pending;
	const auto Gather = [&Pending](int32 Rel) { return [&Pending, Rel](const FTuple& Tuple) { Pending.Add({Rel, Tuple}); return true; }; };
	// A stratum whose rules read none of its own relations (no recursion) is done after one pass: what it derives
	// needs no frontier.
	bool bRecursive = false;
	for (const int32 Index : Strata[Stratum])
	{
		for (const FLiteral& Literal : Rules[Index].Body)
		{
			bRecursive |= Literal.Kind == FLiteral::EKind::Atom && !Literal.bNegated && Rels[Literal.Rel].Stratum == Stratum;
		}
	}
	// Each fact derived is hashed into its relation (and that relation's indexes), and a new one into the next delta.
	const auto Land = [&](TMap<int32, FRelation>& Into)
	{
		for (const TPair<int32, FTuple>& Each : Pending)
		{
			if (Insert(Now[Each.Key], Each.Value) && bRecursive)
			{
				Insert(Into.FindOrAdd(Each.Key), Each.Value);
			}
		}
		Pending.Reset();
	};
	if (bProfiling)
	{
		RuleSeconds.SetNumZeroed(Rules.Num());
		RuleEmitted.SetNumZeroed(Rules.Num());
	}
	// A rule's join and the landing of what it derived, timed when profiling.
	const auto Timed = [&](int32 Index, TMap<int32, FRelation>& Into, TFunctionRef<void()> Fn)
	{
		const double T0 = bProfiling ? FPlatformTime::Seconds() : 0.0;
		Fn();
		const int32 Emitted = Pending.Num();
		Land(Into);
		if (bProfiling)
		{
			RuleSeconds[Index] += FPlatformTime::Seconds() - T0;
			RuleEmitted[Index] += Emitted;
		}
	};
	for (const int32 Index : Strata[Stratum])
	{
		Timed(Index, Frontier, [&]() { Join(Rules[Index], INDEX_NONE, nullptr, EView::Now, nullptr, Gather(Rules[Index].Head.Rel)); });
	}
	// Each round spends its own making (RoundSteps) and a step for each literal it looks at for a delta.
	while (Frontier.Num() > 0 && Spend(RoundSteps))
	{
		TMap<int32, FRelation> Next;
		for (const int32 Index : Strata[Stratum])
		{
			const FRule& Rule = Rules[Index];
			for (int32 At = 0; At < Rule.Body.Num() && Spend(1); ++At)
			{
				const FLiteral& Literal = Rule.Body[At];
				FRelation* Delta = Literal.Kind == FLiteral::EKind::Atom && !Literal.bNegated && Rels[Literal.Rel].Stratum == Stratum
					? Frontier.Find(Literal.Rel) : nullptr;
				if (Delta)
				{
					Timed(Index, Next, [&]() { Join(Rule, At, Delta, EView::Now, nullptr, Gather(Rule.Head.Rel)); });
				}
			}
		}
		Frontier = MoveTemp(Next);
	}
}

} // namespace McpDatalog
