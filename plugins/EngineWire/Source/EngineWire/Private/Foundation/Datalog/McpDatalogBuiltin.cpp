// Copyright (c) 2025 EngineWire Contributors
//
// The pure parts of evaluation (McpDatalogBuiltin.h): the variables an expression or literal uses, the order values
// compare in and what a value means as a condition. The operators are McpDatalogOperators.cpp.

#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog::Builtin
{
void ExprVars(const FRule& Rule, int32 Expr, TArray<int32>& Out)
{
	const FExpr& E = Rule.Exprs[Expr];
	if (E.Kind == FExpr::EKind::Var)
	{
		Out.AddUnique(E.Id);
	}
	for (const int32 Arg : E.Args)
	{
		ExprVars(Rule, Arg, Out);
	}
}

/** The variables a literal needs bound before it can run, and those it binds when it runs. */
void Needs(const FRule& Rule, const FLiteral& Literal, const TBitArray<>& Bound, TArray<int32>& OutNeeds, TArray<int32>& OutBinds)
{
	switch (Literal.Kind)
	{
	case FLiteral::EKind::Atom:
		for (const FTerm& Term : Literal.Args)
		{
			if (Term.Kind == FTerm::EKind::Var)
			{
				(Literal.bNegated ? OutNeeds : OutBinds).AddUnique(Term.Id);
			}
		}
		break;
	case FLiteral::EKind::Compare:
	{
		TArray<int32> Left, Right;
		ExprVars(Rule, Literal.Left, Left);
		ExprVars(Rule, Literal.Right, Right);
		const FExpr& L = Rule.Exprs[Literal.Left];
		const FExpr& R = Rule.Exprs[Literal.Right];
		// x = e binds x once e's variables are bound (and the same the other way round).
		if (Literal.Code == EOp::Eq && L.Kind == FExpr::EKind::Var && !Bound[L.Id] && !Right.Contains(L.Id))
		{
			OutNeeds = Right;
			OutBinds.Add(L.Id);
		}
		else if (Literal.Code == EOp::Eq && R.Kind == FExpr::EKind::Var && !Bound[R.Id] && !Left.Contains(R.Id))
		{
			OutNeeds = Left;
			OutBinds.Add(R.Id);
		}
		else
		{
			OutNeeds = Left;
			for (const int32 Var : Right)
			{
				OutNeeds.AddUnique(Var);
			}
		}
		break;
	}
	case FLiteral::EKind::Aggregate:
	{
		const FAggregate& Agg = Rule.Aggregates[Literal.Agg];
		OutNeeds = Agg.Group;
		if (!Bound[Agg.Result])
		{
			OutBinds.Add(Agg.Result);
		}
		break;
	}
	}
}

int32 Compare(const FValue& A, const FValue& B)
{
	if (A.IsNumeric() && B.IsNumeric())
	{
		if (A.Type == EType::Number && B.Type == EType::Number)
		{
			return A.Int < B.Int ? -1 : A.Int > B.Int ? 1 : 0;
		}
		const double X = A.AsReal(), Y = B.AsReal();
		return X < Y ? -1 : X > Y ? 1 : 0;
	}
	if (A.IsNumeric() != B.IsNumeric())
	{
		return A.IsNumeric() ? -1 : 1; // never equal; a fixed order between the kinds
	}
	return FCString::Strcmp(*A.Text, *B.Text) < 0 ? -1 : A.Text.Equals(B.Text, ESearchCase::CaseSensitive) ? 0 : 1;
}

bool Truth(const FValue& V)
{
	return V.Type == EType::Symbol ? !V.Text.IsEmpty() : V.AsReal() != 0.0;
}

} // namespace McpDatalog::Builtin
