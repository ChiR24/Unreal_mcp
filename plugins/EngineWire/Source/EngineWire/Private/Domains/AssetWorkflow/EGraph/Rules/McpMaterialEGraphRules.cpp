// Copyright (c) 2025 EngineWire Contributors
//
// The material e-graph's rewrite rules: identities exact in floats, interval-guarded rules, mask algebra, and (fast
// math) the real-arithmetic identities, never reassociating large-world values.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"

namespace McpMaterialEGraph
{
namespace
{
bool WidthIs(const FMcpEGraph& Graph, FMcpEClassId Class, FMcpEClassId Of)
{
	const int32 A = Graph.Data(Class).Width, B = Graph.Data(Of).Width;
	return A > 0 && A == B;
}

bool NoLwc(const FMcpEGraph& Graph, std::initializer_list<FMcpEClassId> Classes)
{
	for (FMcpEClassId Class : Classes)
	{
		if (Graph.Data(Class).Flags & Lwc)
		{
			return false;
		}
	}
	return true;
}

FMcpEClassId Splat(FMcpEGraph& Graph, double Value, int32 Width)
{
	if (Width == 1)
	{
		return Graph.AddNum(Value);
	}
	if (Width < 2 || Width > 4)
	{
		return INDEX_NONE;
	}
	TArray<FMcpEClassId> Parts;
	for (int32 Index = 0; Index < Width; ++Index)
	{
		Parts.Add(Graph.AddNum(Value));
	}
	return Graph.AddOp(Width == 2 ? V2 : Width == 3 ? V3 : V4, Parts);
}

FMcpRewrite::FCondition SameWidth(const TCHAR* Var)
{
	const FName Name(Var);
	return [Name](const FMcpEGraph& Graph, FMcpEClassId Class, const FMcpSubst& Subst) { return WidthIs(Graph, Class, Subst.Get(Name)); };
}

FMcpRewrite::FCondition NoLwcIn(std::initializer_list<const TCHAR*> Vars)
{
	TArray<FName> Names;
	for (const TCHAR* Var : Vars)
	{
		Names.Add(FName(Var));
	}
	return [Names](const FMcpEGraph& Graph, FMcpEClassId Class, const FMcpSubst& Subst)
	{
		if (Graph.Data(Class).Flags & Lwc)
		{
			return false;
		}
		for (const FName& Name : Names)
		{
			if (Graph.Data(Subst.Get(Name)).Flags & Lwc)
			{
				return false;
			}
		}
		return true;
	};
}

// A constant of the matched class's width (x * 0, x - x).
FMcpRewrite::FDynamicApplier SplatOfClass(double Value)
{
	return [Value](FMcpEGraph& Graph, FMcpEClassId Class, const FMcpSubst&) { return Splat(Graph, Value, Graph.Data(Class).Width); };
}
} // namespace

TArray<FMcpRewrite> Rules(const FRuleOptions& Options)
{
	TArray<FMcpRewrite> R;
	auto Rule = [&R](const TCHAR* Name, const TCHAR* Lhs, const TCHAR* Rhs, FMcpRewrite::FCondition Condition = nullptr)
	{
		R.Add(FMcpRewrite::Pattern(Name, Lhs, Rhs, MoveTemp(Condition)));
	};
	auto Both = [&R](const TCHAR* Name, const TCHAR* Lhs, const TCHAR* Rhs, FMcpRewrite::FCondition Condition = nullptr)
	{
		R.Append(FMcpRewrite::Both(Name, Lhs, Rhs, MoveTemp(Condition)));
	};

	// Commutativity: exact in IEEE floats.
	Rule(TEXT("commute-add"), TEXT("(Add ?a ?b)"), TEXT("(Add ?b ?a)"));
	Rule(TEXT("commute-mul"), TEXT("(Mul ?a ?b)"), TEXT("(Mul ?b ?a)"));
	Rule(TEXT("commute-min"), TEXT("(Min ?a ?b)"), TEXT("(Min ?b ?a)"));
	Rule(TEXT("commute-max"), TEXT("(Max ?a ?b)"), TEXT("(Max ?b ?a)"));
	Rule(TEXT("commute-dot"), TEXT("(Dot ?a ?b)"), TEXT("(Dot ?b ?a)"));

	// Identities that hold bit for bit (a scalar constant broadcasts, so the width is ?a's).
	Rule(TEXT("add-0"), TEXT("(Add ?a 0)"), TEXT("?a"));
	Rule(TEXT("sub-0"), TEXT("(Sub ?a 0)"), TEXT("?a"));
	Rule(TEXT("mul-1"), TEXT("(Mul ?a 1)"), TEXT("?a"));
	Rule(TEXT("div-1"), TEXT("(Div ?a 1)"), TEXT("?a"));
	Rule(TEXT("pow-1"), TEXT("(PPow ?a 1)"), TEXT("?a")); // the translator folds this one itself: keep the forms equal
	Both(TEXT("one-minus"), TEXT("(OneMinus ?a)"), TEXT("(Sub 1 ?a)"));
	Rule(TEXT("one-minus-twice"), TEXT("(OneMinus (OneMinus ?a))"), TEXT("?a"));
	Rule(TEXT("min-self"), TEXT("(Min ?a ?a)"), TEXT("?a"));
	Rule(TEXT("max-self"), TEXT("(Max ?a ?a)"), TEXT("?a"));
	Rule(TEXT("sat-twice"), TEXT("(Sat (Sat ?a))"), TEXT("(Sat ?a)"));
	Rule(TEXT("abs-twice"), TEXT("(Abs (Abs ?a))"), TEXT("(Abs ?a)"));
	Both(TEXT("clamp-01-is-sat"), TEXT("(Clamp ?a 0 1)"), TEXT("(Sat ?a)"));
	Both(TEXT("clamp-is-min-max"), TEXT("(Clamp ?a ?lo ?hi)"), TEXT("(Min (Max ?a ?lo) ?hi)"));
	Rule(TEXT("switch-same"), TEXT("(SSwitch ?n ?a ?a)"), TEXT("?a"));

	// Interval facts: an operation that cannot change a value in its range is the value.
	R.Add(FMcpRewrite::Dynamic(TEXT("sat-in-range"), TEXT("(Sat ?a)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
	{
		const FMcpEClassData& A = Graph.Data(S[TEXT("?a")]);
		return A.Lo >= 0.0 && A.Hi <= 1.0 ? S[TEXT("?a")] : INDEX_NONE;
	}));
	R.Add(FMcpRewrite::Dynamic(TEXT("abs-nonnegative"), TEXT("(Abs ?a)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
	{
		return Graph.Data(S[TEXT("?a")]).Lo >= 0.0 ? S[TEXT("?a")] : INDEX_NONE;
	}));
	R.Add(FMcpRewrite::Dynamic(TEXT("max-below"), TEXT("(Max ?a ?b)"), [](FMcpEGraph& Graph, FMcpEClassId Class, const FMcpSubst& S) -> FMcpEClassId
	{
		// max(a, b) is a when b never exceeds a's lowest value.
		const FMcpEClassData& A = Graph.Data(S[TEXT("?a")]);
		const FMcpEClassData& B = Graph.Data(S[TEXT("?b")]);
		return B.Hi <= A.Lo && WidthIs(Graph, Class, S[TEXT("?a")]) ? S[TEXT("?a")] : INDEX_NONE;
	}));
	R.Add(FMcpRewrite::Dynamic(TEXT("min-above"), TEXT("(Min ?a ?b)"), [](FMcpEGraph& Graph, FMcpEClassId Class, const FMcpSubst& S) -> FMcpEClassId
	{
		const FMcpEClassData& A = Graph.Data(S[TEXT("?a")]);
		const FMcpEClassData& B = Graph.Data(S[TEXT("?b")]);
		return B.Lo >= A.Hi && WidthIs(Graph, Class, S[TEXT("?a")]) ? S[TEXT("?a")] : INDEX_NONE;
	}));


	// Masks and appends: picking components of a known shape.
	R.Add(FMcpRewrite::Dynamic(TEXT("mask-all"), TEXT("(Mask ?m ?a)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
	{
		const FString Picked = Letters(Graph, S[TEXT("?m")]);
		const int32 Width = Graph.Data(S[TEXT("?a")]).Width;
		return Width > 0 && Picked == FString(TEXT("RGBA")).Left(Width) ? S[TEXT("?a")] : INDEX_NONE;
	}));
	R.Add(FMcpRewrite::Dynamic(TEXT("mask-mask"), TEXT("(Mask ?m (Mask ?n ?a))"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
	{
		const FString Outer = Letters(Graph, S[TEXT("?m")]);
		const FString Inner = Letters(Graph, S[TEXT("?n")]);
		FString Picked;
		for (TCHAR Letter : Outer)
		{
			const int32 Index = Component(Letter);
			if (!Inner.IsValidIndex(Index))
			{
				return INDEX_NONE;
			}
			Picked.AppendChar(Inner[Index]);
		}
		// A mask keeps components in order and once each, like ComponentMask: anything else is not one mask.
		for (int32 Index = 1; Index < Picked.Len(); ++Index)
		{
			if (Component(Picked[Index]) <= Component(Picked[Index - 1]))
			{
				return INDEX_NONE;
			}
		}
		return Graph.AddOp(Mask, {Graph.AddSym(FName(*Picked)), S[TEXT("?a")]});
	}));
	R.Add(FMcpRewrite::Dynamic(TEXT("mask-append"), TEXT("(Mask ?m (Append ?a ?b))"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
	{
		// All picked components from one side: a mask of that side alone.
		const FString Picked = Letters(Graph, S[TEXT("?m")]);
		const int32 WidthA = Graph.Data(S[TEXT("?a")]).Width;
		const int32 WidthB = Graph.Data(S[TEXT("?b")]).Width;
		if (WidthA <= 0 || WidthB <= 0 || Picked.IsEmpty())
		{
			return INDEX_NONE;
		}
		bool bAllA = true, bAllB = true;
		FString Shifted;
		for (TCHAR Letter : Picked)
		{
			const int32 Index = Component(Letter);
			bAllA &= Index < WidthA;
			bAllB &= Index >= WidthA && Index < WidthA + WidthB;
			if (Index >= WidthA)
			{
				Shifted.AppendChar(TEXT("RGBA")[Index - WidthA]);
			}
		}
		if (bAllA)
		{
			return Graph.AddOp(Mask, {S[TEXT("?m")], S[TEXT("?a")]});
		}
		if (bAllB)
		{
			return Graph.AddOp(Mask, {Graph.AddSym(FName(*Shifted)), S[TEXT("?b")]});
		}
		return INDEX_NONE;
	}));
	R.Add(FMcpRewrite::Dynamic(TEXT("append-masks"), TEXT("(Append (Mask ?m ?a) (Mask ?n ?a))"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
	{
		// Two masks of one value side by side, in order and without a repeat: one mask.
		const FString Picked = Letters(Graph, S[TEXT("?m")]) + Letters(Graph, S[TEXT("?n")]);
		for (int32 Index = 1; Index < Picked.Len(); ++Index)
		{
			if (Component(Picked[Index]) <= Component(Picked[Index - 1]))
			{
				return INDEX_NONE;
			}
		}
		return Graph.AddOp(Mask, {Graph.AddSym(FName(*Picked)), S[TEXT("?a")]});
	}));

	if (Options.bFastMath)
	{
		// Real-arithmetic identities: equal except for infinities, NaNs and the last bit of rounding.
		Both(TEXT("assoc-add"), TEXT("(Add ?a (Add ?b ?c))"), TEXT("(Add (Add ?a ?b) ?c)"), NoLwcIn({TEXT("?a"), TEXT("?b"), TEXT("?c")}));
		Both(TEXT("assoc-mul"), TEXT("(Mul ?a (Mul ?b ?c))"), TEXT("(Mul (Mul ?a ?b) ?c)"), NoLwcIn({TEXT("?a"), TEXT("?b"), TEXT("?c")}));
		Both(TEXT("distribute-add"), TEXT("(Mul ?a (Add ?b ?c))"), TEXT("(Add (Mul ?a ?b) (Mul ?a ?c))"), NoLwcIn({TEXT("?a"), TEXT("?b"), TEXT("?c")}));
		Both(TEXT("distribute-sub"), TEXT("(Mul ?a (Sub ?b ?c))"), TEXT("(Sub (Mul ?a ?b) (Mul ?a ?c))"), NoLwcIn({TEXT("?a"), TEXT("?b"), TEXT("?c")}));
		Both(TEXT("sub-is-add-neg"), TEXT("(Sub ?a ?b)"), TEXT("(Add ?a (Mul ?b -1))"), NoLwcIn({TEXT("?a"), TEXT("?b")}));
		Both(TEXT("lerp-expand"), TEXT("(Lerp ?a ?b ?t)"), TEXT("(Add ?a (Mul (Sub ?b ?a) ?t))"), NoLwcIn({TEXT("?a"), TEXT("?b"), TEXT("?t")}));
		// lerp(a, b, t) is a + t * (b - a): an infinity or NaN in b - a or t survives the multiply by 0, a + (b - a) is
		// not b once rounded, and a * a overflows or underflows where |a| does not.
		Rule(TEXT("lerp-same"), TEXT("(Lerp ?a ?a ?t)"), TEXT("?a"), SameWidth(TEXT("?a")));
		Rule(TEXT("lerp-0"), TEXT("(Lerp ?a ?b 0)"), TEXT("?a"), SameWidth(TEXT("?a")));
		Rule(TEXT("lerp-1"), TEXT("(Lerp ?a ?b 1)"), TEXT("?b"), SameWidth(TEXT("?b")));
		Rule(TEXT("sqrt-square"), TEXT("(Sqrt (Mul ?a ?a))"), TEXT("(Abs ?a)"));
		Rule(TEXT("add-sub-cancel"), TEXT("(Sub (Add ?a ?b) ?b)"), TEXT("?a"), SameWidth(TEXT("?a")));
		Rule(TEXT("sub-add-cancel"), TEXT("(Add (Sub ?a ?b) ?b)"), TEXT("?a"), SameWidth(TEXT("?a")));
		R.Add(FMcpRewrite::Dynamic(TEXT("mul-0"), TEXT("(Mul ?a 0)"), SplatOfClass(0.0)));
		R.Add(FMcpRewrite::Dynamic(TEXT("sub-self"), TEXT("(Sub ?a ?a)"), SplatOfClass(0.0)));
		R.Add(FMcpRewrite::Dynamic(TEXT("div-self"), TEXT("(Div ?a ?a)"), SplatOfClass(1.0)));
		R.Add(FMcpRewrite::Dynamic(TEXT("div-by-constant"), TEXT("(Div ?a ?c)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			const FMcpEClassData& C = Graph.Data(S[TEXT("?c")]);
			if (!C.bConst || C.Const.Num() != 1 || C.Const[0] == 0.0)
			{
				return INDEX_NONE;
			}
			return Graph.AddOp(Mul, {S[TEXT("?a")], Graph.AddNum(F32(1.0 / C.Const[0]))});
		}));
		// PositiveClampedPow(x, n) is 0 for x <= 2.98e-8 and pow(x, n) otherwise, and a GPU pow is exp2(n * log2(x)): x * x
		// agrees with it only to rounding, so these are fast-math rules, not exact ones.
		R.Add(FMcpRewrite::Dynamic(TEXT("pow-2"), TEXT("(PPow ?a 2)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			const FMcpEClassId A = S[TEXT("?a")];
			const FMcpEClassId Base = Graph.Data(A).Lo >= 0.0 ? A : Graph.AddOp(Max, {A, Graph.AddNum(0.0)});
			return Graph.AddOp(Mul, {Base, Base});
		}));
		R.Add(FMcpRewrite::Dynamic(TEXT("pow-3"), TEXT("(PPow ?a 3)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			const FMcpEClassId A = S[TEXT("?a")];
			const FMcpEClassId Base = Graph.Data(A).Lo >= 0.0 ? A : Graph.AddOp(Max, {A, Graph.AddNum(0.0)});
			return Graph.AddOp(Mul, {Graph.AddOp(Mul, {Base, Base}), Base});
		}));
		R.Add(FMcpRewrite::Dynamic(TEXT("pow-4"), TEXT("(PPow ?a 4)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			const FMcpEClassId A = S[TEXT("?a")];
			const FMcpEClassId Base = Graph.Data(A).Lo >= 0.0 ? A : Graph.AddOp(Max, {A, Graph.AddNum(0.0)});
			const FMcpEClassId Square = Graph.AddOp(Mul, {Base, Base});
			return Graph.AddOp(Mul, {Square, Square});
		}));
		R.Add(FMcpRewrite::Dynamic(TEXT("pow-half"), TEXT("(PPow ?a 0.5)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			// PositiveClampedPow(x, 0.5) and sqrt(max(x, 0)) differ only for 0 < x <= 2.98e-8, by under 1.8e-4.
			const FMcpEClassId A = S[TEXT("?a")];
			return Graph.AddOp(Sqrt, {Graph.Data(A).Lo >= 0.0 ? A : Graph.AddOp(Max, {A, Graph.AddNum(0.0)})});
		}));
	}
	return R;
}
} // namespace McpMaterialEGraph
