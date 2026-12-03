// Copyright (c) 2025 EngineWire Contributors
//
// Lowering a Soufflé rule (McpSouffleLowering.h): its body, aggregates included, and its head.

#include "Foundation/Datalog/Souffle/McpSouffleLowering.h"

namespace McpDatalog
{
bool FSouffleLowering::Body(const TArray<Souffle::FLiteral>& Literals, TArray<FLiteral>& Into, bool bInAggregate)
{
	for (const Souffle::FLiteral& L : Literals)
	{
		Line = L.Line;
		switch (L.Kind)
		{
		case Souffle::FLiteral::EKind::Atom:
		case Souffle::FLiteral::EKind::Negated:
			if (!Atom(L.Relation, L.Args, L.Kind == Souffle::FLiteral::EKind::Negated, Into))
			{
				return false;
			}
			break;
		case Souffle::FLiteral::EKind::Compare:
		{
			FLiteral Out;
			Out.Kind = FLiteral::EKind::Compare;
			Out.Op = L.Op;
			Out.Left = Expr(L.Args[0]);
			Out.Right = Expr(L.Args[1]);
			if (Out.Left == INDEX_NONE || Out.Right == INDEX_NONE)
			{
				return false;
			}
			Into.Add(Out);
			break;
		}
		case Souffle::FLiteral::EKind::Aggregate:
		{
			if (bInAggregate)
			{
				return Fail(TEXT("an aggregate inside an aggregate is not supported: aggregate into a relation first"));
			}
			FAggregate Agg;
			Agg.Op = L.Op;
			Agg.Result = Var(L.Args[0].Name);
			if (L.Args.Num() > 1)
			{
				Agg.Target = Expr(L.Args[1]);
				if (Agg.Target == INDEX_NONE)
				{
					return false;
				}
			}
			if (!Body(L.Body, Agg.Body, true))
			{
				return false;
			}
			FLiteral Out;
			Out.Kind = FLiteral::EKind::Aggregate;
			Out.Agg = Rule->Aggregates.Add(MoveTemp(Agg));
			Into.Add(Out);
			break;
		}
		}
	}
	return true;
}

bool FSouffleLowering::LowerRule(const Souffle::FRule& In)
{
	FRule& Out = Engine.Rules.AddDefaulted_GetRef();
	Rule = &Out;
	Vars.Reset();
	VarTypes.Reset();
	Line = In.Line;
	Out.Line = In.Line;
	Out.Head.Kind = FLiteral::EKind::Atom;
	Out.Head.Rel = Engine.RelByName[In.Head];
	if (!Body(In.Body, Out.Body, false))
	{
		return false;
	}
	Line = In.Line;
	const TArray<EType>& Types = Engine.Rels[Out.Head.Rel].Types;
	for (int32 Col = 0; Col < In.HeadArgs.Num(); ++Col)
	{
		const Souffle::FTerm& Arg = In.HeadArgs[Col];
		FTerm& Term = Out.Head.Args.AddDefaulted_GetRef();
		if (Arg.Kind == Souffle::FTerm::EKind::Anonymous)
		{
			return Fail(TEXT("a head cannot hold _"));
		}
		if (Arg.Kind == Souffle::FTerm::EKind::Variable)
		{
			Term.Kind = FTerm::EKind::Var;
			Term.Id = Var(Arg.Name);
			continue;
		}
		const int32 Index = Expr(Arg);
		if (Index == INDEX_NONE)
		{
			return false;
		}
		if (Out.Exprs[Index].Kind == FExpr::EKind::Const)
		{
			FValue Value = Engine.Values[Out.Exprs[Index].Id];
			if (Types[Col] == EType::Float && Value.Type == EType::Number)
			{
				Value = FValue::Float(double(Value.Int));
			}
			Term.Kind = FTerm::EKind::Const;
			Term.Id = Engine.Intern(Value);
			continue;
		}
		Term.Kind = FTerm::EKind::Expr;
		Term.Id = Index;
	}
	return Check();
}
} // namespace McpDatalog
