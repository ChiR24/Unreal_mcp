// Copyright (c) 2025 EngineWire Contributors
//
// Typing a lowered Soufflé rule (McpSouffleLowering.h): each variable and expression gets one type, from the columns
// it fills, the constants and functors it meets and the assignments that bind it.

#include "Foundation/Datalog/Souffle/McpSouffleLowering.h"

namespace McpDatalog
{
EType FSouffleLowering::LowerType(Souffle::EType T)
{
	return T == Souffle::EType::Symbol ? EType::Symbol : T == Souffle::EType::Number ? EType::Number : EType::Float;
}

const TCHAR* FSouffleLowering::TypeName(EType T)
{
	return T == EType::Symbol ? TEXT("symbol") : T == EType::Number ? TEXT("number") : TEXT("float");
}


bool FSouffleLowering::SetType(int32 V, EType T, const FString& Where)
{
	if (VarTypes[V].IsSet() && VarTypes[V].GetValue() != T)
	{
		// A number used where a float is wanted is that float; anything else is a mistake.
		const bool bWiden = (VarTypes[V].GetValue() == EType::Number && T == EType::Float) ||
			(VarTypes[V].GetValue() == EType::Float && T == EType::Number);
		if (!bWiden)
		{
			FString VarName = TEXT("?");
			for (const TPair<FString, int32>& Each : Vars) if (Each.Value == V) VarName = Each.Key;
			return Fail(FString::Printf(TEXT("%s is a %s and a %s (%s)"), *VarName, TypeName(VarTypes[V].GetValue()), TypeName(T), *Where));
		}
		return true;
	}
	VarTypes[V] = T;
	return true;
}

TOptional<EType> FSouffleLowering::TypeOf(int32 Index)
{
	FExpr& E = Rule->Exprs[Index];
	using T = EType;
	TArray<TOptional<T>> Args;
	for (const int32 Arg : E.Args)
	{
		Args.Add(TypeOf(Arg));
		if (!Args.Last().IsSet())
		{
			return {};
		}
	}
	auto Numeric = [&]() { return Args.ContainsByPredicate([](const TOptional<T>& A) { return A.GetValue() == T::Symbol; }) ? false : true; };
	auto Widest = [&]() { return Args.ContainsByPredicate([](const TOptional<T>& A) { return A.GetValue() == T::Float; }) ? T::Float : T::Number; };
	TOptional<T> Out;
	switch (E.Kind)
	{
	case FExpr::EKind::Const: Out = E.Type; break;
	case FExpr::EKind::Var: Out = VarTypes[E.Id]; break;
	case FExpr::EKind::Negate:
		if (!Numeric()) { Fail(TEXT("- applies to numbers")); return {}; }
		Out = Args[0];
		break;
	case FExpr::EKind::Binary:
		if (!Numeric()) { Fail(FString::Printf(TEXT("%s applies to numbers, not symbols (cat joins symbols)"), *E.Op)); return {}; }
		if ((E.Op == TEXT("band") || E.Op == TEXT("bor") || E.Op == TEXT("bxor")) && Widest() == T::Float)
		{
			Fail(FString::Printf(TEXT("%s applies to whole numbers"), *E.Op));
			return {};
		}
		Out = E.Op == TEXT("land") || E.Op == TEXT("lor") ? T::Number : Widest();
		break;
	case FExpr::EKind::Call:
	{
		const FString& F = E.Op;
		auto Want = [&](std::initializer_list<T> Types) -> bool
		{
			int32 I = 0;
			for (const T Type : Types)
			{
				if (I >= Args.Num() || (Args[I].GetValue() != Type && !(Type == T::Float && Args[I].GetValue() == T::Number)))
				{
					return Fail(FString::Printf(TEXT("%s's argument %d should be a %s"), *F, I + 1, TypeName(Type)));
				}
				++I;
			}
			return I == Args.Num() || Fail(FString::Printf(TEXT("%s takes %d argument(s)"), *F, I));
		};
		if (F.StartsWith(TEXT("@")))
		{
			const Souffle::FFunctorDecl* Decl = FunctorDecls[F.Mid(1)];
			for (int32 I = 0; I < Args.Num(); ++I)
			{
				const T Param = LowerType(Decl->Params[I]);
				if (Args[I].GetValue() != Param && !(Param == T::Float && Args[I].GetValue() == T::Number))
				{
					Fail(FString::Printf(TEXT("%s's argument %d should be a %s"), *F, I + 1, TypeName(Param)));
					return {};
				}
			}
			Out = LowerType(Decl->Result);
		}
		else if (F == TEXT("cat"))
		{
			for (const TOptional<T>& A : Args)
			{
				if (A.GetValue() != T::Symbol) { Fail(TEXT("cat joins symbols (to_string turns a number into one)")); return {}; }
			}
			Out = T::Symbol;
		}
		else if (F == TEXT("strlen") || F == TEXT("ord")) { if (!Want({T::Symbol})) return {}; Out = T::Number; }
		else if (F == TEXT("lower") || F == TEXT("upper")) { if (!Want({T::Symbol})) return {}; Out = T::Symbol; }
		else if (F == TEXT("substr")) { if (!Want({T::Symbol, T::Number, T::Number})) return {}; Out = T::Symbol; }
		else if (F == TEXT("to_string")) { if (Args.Num() != 1) { Fail(TEXT("to_string takes 1 argument")); return {}; } Out = T::Symbol; }
		else if (F == TEXT("to_number") || F == TEXT("to_unsigned")) { if (Args.Num() != 1) { Fail(TEXT("to_number takes 1 argument")); return {}; } Out = T::Number; }
		else if (F == TEXT("to_float")) { if (Args.Num() != 1) { Fail(TEXT("to_float takes 1 argument")); return {}; } Out = T::Float; }
		else if (F == TEXT("min") || F == TEXT("max"))
		{
			const bool bSymbols = Args.Num() > 0 && !Args.ContainsByPredicate([](const TOptional<T>& A) { return A.GetValue() != T::Symbol; });
			if (!bSymbols && !Numeric()) { Fail(FString::Printf(TEXT("%s compares numbers with numbers or symbols with symbols"), *F)); return {}; }
			Out = bSymbols ? T::Symbol : Widest();
		}
		else
		{
			Fail(FString::Printf(TEXT("%s is not a functor"), *F));
			return {};
		}
		break;
	}
	}
	if (Out.IsSet())
	{
		E.Type = Out.GetValue();
	}
	return Out;
}

bool FSouffleLowering::Check()
{
	using T = EType;
	for (bool bLearned = true; bLearned && Error.IsEmpty();)
	{
		bLearned = false;
		const auto Visit = [&](const TArray<FLiteral>& Literals)
		{
			for (const FLiteral& L : Literals)
			{
				if (L.Kind == FLiteral::EKind::Compare && L.Op == TEXT("="))
				{
					const FExpr& A = Rule->Exprs[L.Left];
					const FExpr& B = Rule->Exprs[L.Right];
					for (const TPair<const FExpr*, int32>& Side : {TPair<const FExpr*, int32>(&A, L.Right), TPair<const FExpr*, int32>(&B, L.Left)})
					{
						if (Side.Key->Kind == FExpr::EKind::Var && !VarTypes[Side.Key->Id].IsSet())
						{
							const TOptional<T> Other = TypeOf(Side.Value);
							if (Other.IsSet())
							{
								VarTypes[Side.Key->Id] = Other.GetValue();
								bLearned = true;
							}
						}
					}
				}
				if (L.Kind == FLiteral::EKind::Aggregate)
				{
					const FAggregate& Agg = Rule->Aggregates[L.Agg];
					TOptional<T> Result;
					if (Agg.Op == TEXT("count")) Result = T::Number;
					else if (Agg.Op == TEXT("mean")) Result = T::Float;
					else Result = TypeOf(Agg.Target);
					if (Result.IsSet() && !VarTypes[Agg.Result].IsSet())
					{
						VarTypes[Agg.Result] = Result.GetValue();
						bLearned = true;
					}
				}
			}
		};
		Visit(Rule->Body);
		for (const FAggregate& Agg : Rule->Aggregates)
		{
			Visit(Agg.Body);
		}
	}
	if (!Error.IsEmpty())
	{
		return false;
	}
	// Every comparison's sides now have types, and they agree.
	const auto Compare = [&](const TArray<FLiteral>& Literals) -> bool
	{
		for (const FLiteral& L : Literals)
		{
			if (L.Kind != FLiteral::EKind::Compare)
			{
				continue;
			}
			const TOptional<T> A = TypeOf(L.Left), B = TypeOf(L.Right);
			if (!A.IsSet() || !B.IsSet())
			{
				return Error.IsEmpty() ? Fail(TEXT("a variable in a comparison is never bound by an atom or an assignment")) : false;
			}
			const bool bSymA = A.GetValue() == T::Symbol, bSymB = B.GetValue() == T::Symbol;
			if ((L.Op.EndsWith(TEXT("contains")) || L.Op.EndsWith(TEXT("match"))) && (!bSymA || !bSymB))
			{
				return Fail(FString::Printf(TEXT("%s compares symbols"), *L.Op));
			}
			if (bSymA != bSymB)
			{
				return Fail(FString::Printf(TEXT("%s compares a %s with a %s"), *L.Op, TypeName(A.GetValue()), TypeName(B.GetValue())));
			}
		}
		return true;
	};
	if (!Compare(Rule->Body))
	{
		return false;
	}
	for (FAggregate& Agg : Rule->Aggregates)
	{
		if (!Compare(Agg.Body))
		{
			return false;
		}
		if (Agg.Target != INDEX_NONE)
		{
			const TOptional<T> Target = TypeOf(Agg.Target);
			if (!Target.IsSet())
			{
				return Fail(TEXT("an aggregate's value is never bound in its body"));
			}
			if ((Agg.Op == TEXT("sum") || Agg.Op == TEXT("mean")) && Target.GetValue() == T::Symbol)
			{
				return Fail(FString::Printf(TEXT("%s adds numbers, not symbols"), *Agg.Op));
			}
		}
	}
	// The head's columns.
	const TArray<T>& Types = Engine.Rels[Rule->Head.Rel].Types;
	for (int32 Col = 0; Col < Rule->Head.Args.Num(); ++Col)
	{
		const FTerm& Term = Rule->Head.Args[Col];
		TOptional<T> Got;
		if (Term.Kind == FTerm::EKind::Var) Got = VarTypes[Term.Id];
		else if (Term.Kind == FTerm::EKind::Expr) Got = TypeOf(Term.Id);
		else if (Term.Kind == FTerm::EKind::Const) Got = Engine.Values[Term.Id].Type;
		if (!Got.IsSet())
		{
			continue; // unbound: Prepare reports the unsafe rule
		}
		if (Got.GetValue() != Types[Col] && !(Types[Col] == T::Float && Got.GetValue() == T::Number))
		{
			return Fail(FString::Printf(TEXT("%s column %d is a %s; the rule gives a %s"), *Engine.Rels[Rule->Head.Rel].Name, Col + 1,
				TypeName(Types[Col]), TypeName(Got.GetValue())));
		}
	}
	return true;
}
} // namespace McpDatalog
