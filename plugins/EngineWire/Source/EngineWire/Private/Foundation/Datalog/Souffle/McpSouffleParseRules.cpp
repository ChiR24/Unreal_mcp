// Copyright (c) 2025 EngineWire Contributors
//
// Rules, alternatives, literals and aggregates of a Soufflé program (McpSouffleParser.h).

#include "Foundation/Datalog/Souffle/McpSouffleParser.h"

namespace McpDatalog::Souffle
{
bool FSouffleParser::Atom(FString& OutRelation, TArray<FTerm>& OutArgs)
{
	if (!Ident(OutRelation) || !Expect(TEXT("(")))
	{
		return false;
	}
	while (!IsPunct(TEXT(")")))
	{
		FTerm Arg;
		if (!Term(Arg))
		{
			return false;
		}
		OutArgs.Add(MoveTemp(Arg));
		if (!IsPunct(TEXT(")")) && !Expect(TEXT(",")))
		{
			return false;
		}
	}
	++At;
	return true;
}

bool FSouffleParser::Clause()
{
	const int32 Line = Peek().Line;
	FRule Head;
	Head.Line = Line;
	if (!Atom(Head.Head, Head.HeadArgs))
	{
		return false;
	}
	if (IsPunct(TEXT(",")))
	{
		return Fail(TEXT("a rule with several heads is not supported: write one rule per head"));
	}
	if (IsPunct(TEXT(".")))
	{
		++At;
		Program.Rules.Add(MoveTemp(Head));
		return true;
	}
	if (!Expect(TEXT(":-")))
	{
		return false;
	}
	TArray<TArray<FLiteral>> Alternatives;
	if (!Disjunction(Alternatives) || !Expect(TEXT(".")))
	{
		return false;
	}
	for (TArray<FLiteral>& Body : Alternatives)
	{
		FRule Rule = Head;
		Rule.Body = MoveTemp(Body);
		Program.Rules.Add(MoveTemp(Rule));
	}
	return true;
}

// a, b ; c, (d ; e) as its alternatives in disjunctive normal form.
bool FSouffleParser::Disjunction(TArray<TArray<FLiteral>>& OutAlternatives)
{
	TArray<TArray<FLiteral>> All;
	do
	{
		TArray<TArray<FLiteral>> Conj;
		if (!Conjunction(Conj))
		{
			return false;
		}
		All.Append(MoveTemp(Conj));
	} while (IsPunct(TEXT(";")) && (++At, true));
	OutAlternatives = MoveTemp(All);
	return true;
}

bool FSouffleParser::Conjunction(TArray<TArray<FLiteral>>& OutAlternatives)
{
	TArray<TArray<FLiteral>> Product = {{}};
	do
	{
		if (IsPunct(TEXT("(")) && LooksLikeGroup())
		{
			++At;
			TArray<TArray<FLiteral>> Inner;
			if (!Deeper([&]() { return Disjunction(Inner); }) || !Expect(TEXT(")")))
			{
				return false;
			}
			const auto Held = [](const TArray<TArray<FLiteral>>& Ways) { int64 N = 0; for (const TArray<FLiteral>& Way : Ways) N += 1 + Way.Num(); return N; };
			if (!Spell(Held(Product) * Inner.Num() + Held(Inner) * Product.Num()))
			{
				return false;
			}
			TArray<TArray<FLiteral>> Next;
			for (const TArray<FLiteral>& Left : Product)
			{
				for (const TArray<FLiteral>& Right : Inner)
				{
					TArray<FLiteral> Both = Left;
					Both.Append(Right);
					Next.Add(MoveTemp(Both));
				}
			}
			Product = MoveTemp(Next);
			continue;
		}
		FLiteral Literal;
		if (!Lit(Literal) || !Spell(Product.Num()))
		{
			return false;
		}
		for (TArray<FLiteral>& Alt : Product)
		{
			Alt.Add(Literal);
		}
	} while (IsPunct(TEXT(",")) && (++At, true));
	OutAlternatives = MoveTemp(Product);
	return true;
}

// A '(' opens a group of literals when, at depth one, a ',' or ';' or a relation call comes before a comparison.
bool FSouffleParser::LooksLikeGroup() const
{
	int32 Depth = 0;
	for (int32 I = At; I < Toks.Num(); ++I)
	{
		const FTok& Tok = Toks[I];
		if (Tok.Kind == ETok::End) return false;
		if (Tok.Kind != ETok::Punct) continue;
		if (Tok.Text == TEXT("(")) ++Depth;
		else if (Tok.Text == TEXT(")")) { if (--Depth == 0) return false; }
		else if (Depth == 1 && (Tok.Text == TEXT(",") || Tok.Text == TEXT(";"))) return true;
		else if (Depth == 1 && (Tok.Text == TEXT("=") || Tok.Text == TEXT("!=") || Tok.Text == TEXT("<") || Tok.Text == TEXT("<=") ||
								Tok.Text == TEXT(">") || Tok.Text == TEXT(">="))) return false;
	}
	return false;
}

bool FSouffleParser::IsCompare(const FTok& Tok)
{
	return Tok.Kind == ETok::Punct && (Tok.Text == TEXT("=") || Tok.Text == TEXT("!=") || Tok.Text == TEXT("<") || Tok.Text == TEXT("<=") ||
									   Tok.Text == TEXT(">") || Tok.Text == TEXT(">="));
}

bool FSouffleParser::Lit(FLiteral& Out)
{
	Out.Line = Peek().Line;
	// !contains(a, b) and !match(a, b) are the tests' complements (op "!contains", "!match"); ! before an atom negates it.
	const bool bNot = IsPunct(TEXT("!"));
	const int32 Name = bNot ? 1 : 0;
	if ((IsIdent(TEXT("contains"), Name) || IsIdent(TEXT("match"), Name)) && IsPunct(TEXT("("), Name + 1))
	{
		At += Name;
		Out.Kind = FLiteral::EKind::Compare;
		Out.Op = (bNot ? TEXT("!") : TEXT("")) + Take().Text;
		++At;
		FTerm A, B;
		if (!Term(A) || !Expect(TEXT(",")) || !Term(B) || !Expect(TEXT(")")))
		{
			return false;
		}
		Out.Args = {MoveTemp(A), MoveTemp(B)};
		return true;
	}
	if (bNot)
	{
		++At;
		Out.Kind = FLiteral::EKind::Negated;
		return Atom(Out.Relation, Out.Args);
	}
	if (Peek().Kind == ETok::Ident && IsPunct(TEXT("("), 1) && !TermFunctors().Contains(Peek().Text))
	{
		Out.Kind = FLiteral::EKind::Atom;
		return Atom(Out.Relation, Out.Args);
	}
	if (IsIdent(TEXT("true")) || IsIdent(TEXT("false")))
	{
		return Fail(TEXT("true and false are not supported as literals"));
	}
	FTerm Left;
	if (!Term(Left))
	{
		return false;
	}
	if (!IsCompare(Peek()))
	{
		return Fail(FString::Printf(TEXT("expected a comparison, found %s"), *Describe(Peek())));
	}
	Out.Op = Take().Text;
	if (Out.Op == TEXT("=") && Peek().Kind == ETok::Ident &&
		(IsIdent(TEXT("count")) || IsIdent(TEXT("sum")) || IsIdent(TEXT("min")) || IsIdent(TEXT("max")) || IsIdent(TEXT("mean"))) &&
		!IsPunct(TEXT("("), 1))
	{
		return Aggregate(MoveTemp(Left), Out);
	}
	FTerm Right;
	if (!Term(Right))
	{
		return false;
	}
	Out.Kind = FLiteral::EKind::Compare;
	Out.Args = {MoveTemp(Left), MoveTemp(Right)};
	return true;
}

bool FSouffleParser::Aggregate(FTerm Result, FLiteral& Out)
{
	if (Result.Kind != FTerm::EKind::Variable)
	{
		return Fail(TEXT("an aggregate's result goes into a variable: V = count : { ... }"));
	}
	Out.Kind = FLiteral::EKind::Aggregate;
	Out.Op = Take().Text;
	Out.Args.Add(MoveTemp(Result));
	if (Out.Op != TEXT("count"))
	{
		FTerm Target;
		if (!Term(Target))
		{
			return false;
		}
		Out.Args.Add(MoveTemp(Target));
	}
	if (!Expect(TEXT(":")))
	{
		return false;
	}
	TArray<TArray<FLiteral>> Alternatives;
	if (IsPunct(TEXT("{")))
	{
		++At;
		if (!Deeper([&]() { return Disjunction(Alternatives); }) || !Expect(TEXT("}")))
		{
			return false;
		}
	}
	else
	{
		FLiteral Single;
		Single.Line = Peek().Line;
		Single.Kind = FLiteral::EKind::Atom;
		if (!Atom(Single.Relation, Single.Args))
		{
			return false;
		}
		Alternatives.Add({MoveTemp(Single)});
	}
	if (Alternatives.Num() != 1)
	{
		return Fail(TEXT("an aggregate's body may not hold ';' alternatives: aggregate over a relation that unions them"));
	}
	Out.Body = MoveTemp(Alternatives[0]);
	return true;
}
} // namespace McpDatalog::Souffle
