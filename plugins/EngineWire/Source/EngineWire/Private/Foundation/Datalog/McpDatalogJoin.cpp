// Copyright (c) 2025 EngineWire Contributors
//
// Joins (McpDatalog.h): a rule's body matched literal by literal over indexed relations, a delta in place of one of
// them, each relation read as it is now or as it was before this Apply.

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"

#include "Internationalization/Regex.h"

namespace McpDatalog
{
FEngine::FSource FEngine::SourceOf(int32 Rel, EView View)
{
	FSource Source;
	Source.Base = &Now[Rel];
	if (View == EView::Before)
	{
		Source.Exclude = &Plus[Rel];
		Source.Include = &Minus[Rel];
	}
	return Source;
}

bool FEngine::Exists(const FLiteral& Literal, const FBinding& Binding, EView View)
{
	FTuple Key;
	Key.N = uint8(Literal.Args.Num());
	FMask Mask = 0;
	for (int32 Col = 0; Col < Key.N; ++Col)
	{
		const FTerm& Term = Literal.Args[Col];
		const int32 Value = Term.Kind == FTerm::EKind::Const ? Term.Id : Term.Kind == FTerm::EKind::Var ? Binding[Term.Id] : INDEX_NONE;
		if (Value != INDEX_NONE)
		{
			Key.V[Col] = Value;
			Mask |= FMask(1 << Col);
		}
	}
	const FMask Full = FMask((1 << Key.N) - 1);
	const FSource Source = SourceOf(Literal.Rel, View);
	const auto Stop = [](const FTuple&) { return false; };
	return !Source.Base->ForEach(Mask, Key, Full, Source.Exclude, Stop) || (Source.Include && !Source.Include->ForEach(Mask, Key, Full, nullptr, Stop));
}

void FEngine::Join(const FRule& Rule, int32 At, FRelation* Delta, EView View, const FTuple* Head, TFunctionRef<bool(const FTuple&)> Emit,
	TArrayView<const FBound> Fixed)
{
	FBinding Binding;
	Binding.Init(INDEX_NONE, Rule.Vars);
	TBitArray<> Bound(false, Rule.Vars);
	for (const FBound& Each : Fixed)
	{
		Binding[Each.Var] = Each.Value;
		Bound[Each.Var] = true;
	}
	if (Head)
	{
		for (int32 Col = 0; Col < Rule.Head.Args.Num(); ++Col)
		{
			const FTerm& Term = Rule.Head.Args[Col];
			if (Term.Kind == FTerm::EKind::Const && Term.Id != Head->V[Col])
			{
				return;
			}
			if (Term.Kind == FTerm::EKind::Var)
			{
				if (Binding[Term.Id] != INDEX_NONE && Binding[Term.Id] != Head->V[Col])
				{
					return;
				}
				Binding[Term.Id] = Head->V[Col];
				Bound[Term.Id] = true;
			}
		}
	}
	bool bUnsafe = false;
	// The common join (nothing pre-bound) runs a plan made at load; others are planned once and kept (copied here:
	// a join inside this one may add plans).
	const TArray<int32> Order = Fixed.Num() == 0 && !Head && Rule.DeltaPlans.IsValidIndex(At + 1) ? Rule.DeltaPlans[At + 1]
		: PlanFor(Rule, At, Bound, bUnsafe);
	if (bUnsafe || Order.Num() != Rule.Body.Num())
	{
		return; // Prepare refuses such rules at load
	}
	FTuple Out;
	Step(Rule, Rule.Body, Order, 0, At, Delta, View, Binding, [&]()
	{
		if (!EmitHead(Rule, Binding, Out))
		{
			return true;
		}
		// A pre-bound head computed from expressions must come out as that head.
		return (Head && !(Out == *Head)) || Emit(Out);
	});
}

bool FEngine::Step(const FRule& Rule, const TArray<FLiteral>& Body, const TArray<int32>& Order, int32 Index, int32 At, FRelation* Delta,
	EView View, FBinding& Binding, TFunctionRef<bool()> Done)
{
	if (Index == Order.Num())
	{
		return Done();
	}
	const FLiteral& Literal = Body[Order[Index]];
	if (Literal.Kind == FLiteral::EKind::Compare)
	{
		const FExpr& L = Rule.Exprs[Literal.Left];
		const FExpr& R = Rule.Exprs[Literal.Right];
		// An assignment: one side a variable not yet bound.
		const EOp Op = Literal.Code;
		const bool bAssign = Op == EOp::Eq;
		const bool bLeftFree = bAssign && L.Kind == FExpr::EKind::Var && Binding[L.Id] == INDEX_NONE;
		const int32 Free = bLeftFree ? L.Id : bAssign && R.Kind == FExpr::EKind::Var && Binding[R.Id] == INDEX_NONE ? R.Id : INDEX_NONE;
		if (Free != INDEX_NONE)
		{
			FValue Value;
			if (!Eval(Rule, bLeftFree ? Literal.Right : Literal.Left, Binding, Value))
			{
				return true;
			}
			Binding[Free] = Intern(Value);
			const bool bGoOn = Step(Rule, Body, Order, Index + 1, At, Delta, View, Binding, Done);
			Binding[Free] = INDEX_NONE;
			return bGoOn;
		}
		FValue ScratchA, ScratchB;
		const FValue* A = Ref(Rule, Literal.Left, Binding, ScratchA);
		const FValue* B = A ? Ref(Rule, Literal.Right, Binding, ScratchB) : nullptr;
		if (!B)
		{
			return true;
		}
		bool bHolds = false;
		const bool bNot = Op == EOp::NotContains || Op == EOp::NotMatch;
		if (Op == EOp::Contains || Op == EOp::NotContains)
		{
			bHolds = A->Type == EType::Symbol && B->Type == EType::Symbol && B->Text.Contains(A->Text, ESearchCase::CaseSensitive);
		}
		else if (Op == EOp::Match || Op == EOp::NotMatch)
		{
			if (A->Type == EType::Symbol && B->Type == EType::Symbol)
			{
				// Soufflé's match is a whole-string regular expression match.
				FRegexMatcher Matcher(FRegexPattern(TEXT("^(?:") + A->Text + TEXT(")$")), B->Text);
				bHolds = Matcher.FindNext();
			}
		}
		else
		{
			const int32 C = Builtin::Compare(*A, *B);
			bHolds = Op == EOp::Eq ? C == 0 : Op == EOp::Ne ? C != 0 : Op == EOp::Lt ? C < 0 : Op == EOp::Le ? C <= 0 : Op == EOp::Gt ? C > 0 : C >= 0;
			// Numbers and symbols never compare as ordered.
			if (A->IsNumeric() != B->IsNumeric() && Op != EOp::Ne)
			{
				bHolds = false;
			}
		}
		return bHolds == bNot || Step(Rule, Body, Order, Index + 1, At, Delta, View, Binding, Done);
	}
	if (Literal.Kind == FLiteral::EKind::Aggregate)
	{
		const FAggregate& Agg = Rule.Aggregates[Literal.Agg];
		int32 Value = INDEX_NONE;
		if (!Aggregate(Rule, Agg, View, Binding, Value))
		{
			return true;
		}
		if (Binding[Agg.Result] != INDEX_NONE)
		{
			return Builtin::Compare(Values[Binding[Agg.Result]], Values[Value]) != 0 || Step(Rule, Body, Order, Index + 1, At, Delta, View, Binding, Done);
		}
		Binding[Agg.Result] = Value;
		const bool bGoOn = Step(Rule, Body, Order, Index + 1, At, Delta, View, Binding, Done);
		Binding[Agg.Result] = INDEX_NONE;
		return bGoOn;
	}

	const bool bFromDelta = Delta && Order[Index] == At;
	FTuple Key;
	Key.N = uint8(Literal.Args.Num());
	FMask Mask = 0;
	const FMask Full = FMask((1 << Key.N) - 1);
	for (int32 Col = 0; Col < Key.N; ++Col)
	{
		const FTerm& Term = Literal.Args[Col];
		const int32 Value = Term.Kind == FTerm::EKind::Const ? Term.Id : Term.Kind == FTerm::EKind::Var ? Binding[Term.Id] : INDEX_NONE;
		if (Value != INDEX_NONE)
		{
			Key.V[Col] = Value;
			Mask |= FMask(1 << Col);
		}
	}
	// Binds the literal's free variables to Tuple (a variable twice in it must match itself), runs the rest, unbinds.
	bool bMatched = false;
	const auto Try = [&](const FTuple& Tuple) -> bool
	{
		TArray<int32, TInlineAllocator<MaxArity>> Set;
		bool bFits = true;
		for (int32 Col = 0; Col < Key.N && bFits; ++Col)
		{
			const FTerm& Term = Literal.Args[Col];
			if (Term.Kind != FTerm::EKind::Var || (Mask & (1 << Col)))
			{
				continue;
			}
			if (Binding[Term.Id] == INDEX_NONE)
			{
				Binding[Term.Id] = Tuple.V[Col];
				Set.Add(Term.Id);
			}
			else
			{
				bFits = Binding[Term.Id] == Tuple.V[Col];
			}
		}
		bool bGoOn = true;
		if (bFits && Literal.bNegated && bFromDelta)
		{
			// A negation drawn from a delta still has to hold in this view: with a `_` in it, the fact that came or went
			// is not the only one it is about (!reach(_, a) is not true again while another reach(r, a) is left).
			bFits = !Exists(Literal, Binding, View);
		}
		if (bFits)
		{
			if (Literal.bNegated && !bFromDelta)
			{
				bMatched = true;
				bGoOn = false; // one match is enough to refute the negation
			}
			else
			{
				bGoOn = Step(Rule, Body, Order, Index + 1, At, Delta, View, Binding, Done);
			}
		}
		for (const int32 Var : Set)
		{
			Binding[Var] = INDEX_NONE;
		}
		return bGoOn;
	};
	if (bFromDelta)
	{
		return Delta->ForEach(Mask, Key, Full, nullptr, Try);
	}
	const FSource Source = SourceOf(Literal.Rel, View);
	if (Literal.bNegated)
	{
		Source.Base->ForEach(Mask, Key, Full, Source.Exclude, Try);
		if (!bMatched && Source.Include)
		{
			Source.Include->ForEach(Mask, Key, Full, nullptr, Try);
		}
		return bMatched ? true : Step(Rule, Body, Order, Index + 1, At, Delta, View, Binding, Done);
	}
	return Scan(Rule, Body, Literal, Binding, Mask, Key, Full, View, Try);
}
} // namespace McpDatalog
