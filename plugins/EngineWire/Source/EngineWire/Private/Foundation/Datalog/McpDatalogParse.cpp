// Copyright (c) 2025 EngineWire Contributors
//
// Reading a program (McpDatalog.h): clingo's Datalog subset to rules, each checked to be safe. A quoted string and a
// plain name with the same text are one value here (clingo keeps "a" and a apart). The program's own facts stay part of
// it, as clingo keeps them beside whatever facts it is given: a fact of a relation that rules derive becomes a rule with
// no body, evaluated in that relation's stratum; a fact of an input relation is kept beside every set of facts given
// (Reset), and removing it (Apply) leaves it, since the program still states it.

#include "Foundation/Datalog/McpDatalog.h"
#include "Foundation/Datalog/McpDatalogLexer.h"

namespace McpDatalog
{
FString FEngine::Load(const FString& Program, bool bDerive)
{
	Clear();
	FLexer Lex{Program};
	TArray<FRule> Facts; // each a ground head with no body
	const auto Fail = [&Lex](const FString& Why) { return FString::Printf(TEXT("line %d: %s"), Lex.Line, *Why); };
	while (Lex.Peek() != TEXT('\0'))
	{
		if (Lex.Eat(TEXT("#show")))
		{
			FString Name, Arity;
			bool bQuoted = false;
			if (!Lex.Word(Name, bQuoted) || !Lex.Eat(TEXT("/")) || !Lex.Word(Arity, bQuoted) || !Lex.Eat(TEXT(".")))
			{
				return Fail(TEXT("#show takes name/arity."));
			}
			Rels[RelOf(Name, FCString::Atoi(*Arity), true)].bShown = true;
			bAnyShown = true;
			continue;
		}
		if (Lex.Peek() == TEXT('#'))
		{
			return Fail(TEXT("only #show is read here; other directives need the full solver."));
		}
		if (Lex.Peek() == TEXT(':'))
		{
			return Fail(TEXT("a constraint (:- ...) is not Datalog: it needs the full solver."));
		}
		TMap<FString, int32> Vars;
		const auto ReadLiteral = [&](FLiteral& Out, FAtomText* Ground) -> FString
		{
			Out.bNegated = Lex.Eat(TEXT("not "));
			FString Name;
			bool bQuoted = false;
			if (!Lex.Word(Name, bQuoted) || bQuoted || !FChar::IsLower(Name[0]))
			{
				return TEXT("expected a predicate name.");
			}
			TArray<FTerm, TInlineAllocator<4>> Args;
			if (Lex.Eat(TEXT("(")))
			{
				do
				{
					FString Word;
					if (!Lex.Word(Word, bQuoted))
					{
						return FString::Printf(TEXT("%s: expected a value or a variable."), *Name);
					}
					FTerm& Term = Args.AddDefaulted_GetRef();
					if (Word == TEXT("_") && !bQuoted)
					{
						Term.Kind = FTerm::EKind::Any;
					}
					else if (IsVariable(Word, bQuoted))
					{
						Term.Kind = FTerm::EKind::Var;
						Term.Id = Vars.Contains(Word) ? Vars[Word] : Vars.Add(Word, Vars.Num());
					}
					else
					{
						Term.Kind = FTerm::EKind::Const;
						Term.Id = Intern(Word);
						if (Ground)
						{
							Ground->Args.Add(Word);
						}
					}
				} while (Lex.Eat(TEXT(",")));
				if (!Lex.Eat(TEXT(")")))
				{
					return FString::Printf(TEXT("%s: expected ) (comparisons, intervals and functions need the full solver)."), *Name);
				}
			}
			// mcp-cap: input (refused with an error naming the limit)
			if (Args.Num() > MaxArity)
			{
				return FString::Printf(TEXT("%s has %d arguments; at most %d here."), *Name, Args.Num(), MaxArity);
			}
			Out.Rel = RelOf(Name, Args.Num(), true);
			Out.Args = Args;
			if (Ground)
			{
				Ground->Name = Name;
			}
			return FString();
		};
		FRule Rule;
		FAtomText Ground;
		FString Error = ReadLiteral(Rule.Head, &Ground);
		if (!Error.IsEmpty() || Rule.Head.bNegated)
		{
			return Fail(Error.IsEmpty() ? TEXT("a head cannot be negated.") : Error);
		}
		if (Lex.Eat(TEXT(".")))
		{
			if (Vars.Num() > 0 || Ground.Args.Num() != Rule.Head.Args.Num())
			{
				return Fail(FString::Printf(TEXT("the fact %s is not ground."), *Ground.Name));
			}
			Facts.Add(MoveTemp(Rule));
			continue;
		}
		if (!Lex.Eat(TEXT(":-")))
		{
			return Fail(FString::Printf(TEXT("after %s, expected . or :- (choice, disjunction and aggregates need the full solver)."), *Ground.Name));
		}
		do
		{
			Error = ReadLiteral(Rule.Body.AddDefaulted_GetRef(), nullptr);
			if (!Error.IsEmpty())
			{
				return Fail(Error);
			}
		} while (Lex.Eat(TEXT(",")) || Lex.Eat(TEXT(";")));
		if (!Lex.Eat(TEXT(".")))
		{
			return Fail(TEXT("expected . at the end of the rule."));
		}
		// Safety: a variable of the head or of a negated literal must be bound by a positive literal.
		TSet<int32> Bound;
		for (const FLiteral& Literal : Rule.Body)
		{
			for (const FTerm& Term : Literal.Args)
			{
				if (!Literal.bNegated && Term.Kind == FTerm::EKind::Var)
				{
					Bound.Add(Term.Id);
				}
			}
		}
		for (const FLiteral* Literal : [&Rule]() { TArray<const FLiteral*> All{&Rule.Head}; for (const FLiteral& L : Rule.Body) All.Add(&L); return All; }())
		{
			for (const FTerm& Term : Literal->Args)
			{
				if ((Term.Kind == FTerm::EKind::Var && !Bound.Contains(Term.Id)) || (Literal == &Rule.Head && Term.Kind == FTerm::EKind::Any))
				{
					return Fail(FString::Printf(TEXT("the rule for %s is unsafe: each variable of its head and of a negated literal must "
						"appear in a positive literal of its body."), *Ground.Name));
				}
			}
		}
		Rule.Vars = Vars.Num();
		Rules.Add(MoveTemp(Rule));
	}
	TSet<int32> Derived;
	for (const FRule& Rule : Rules)
	{
		Derived.Add(Rule.Head.Rel);
	}
	for (FRule& Fact : Facts)
	{
		if (Derived.Contains(Fact.Head.Rel))
		{
			Rules.Add(MoveTemp(Fact));
			continue;
		}
		FTuple Tuple;
		Tuple.N = uint8(Fact.Head.Args.Num());
		for (int32 At = 0; At < Fact.Head.Args.Num(); ++At)
		{
			Tuple.V[At] = Fact.Head.Args[At].Id;
		}
		Stated.FindOrAdd(Fact.Head.Rel).Add(Tuple);
	}
	const FString Stratified = Stratify();
	if (!Stratified.IsEmpty())
	{
		return Stratified;
	}
	const FString Prepared = Prepare();
	if (!Prepared.IsEmpty())
	{
		return Prepared;
	}
	if (bDerive)
	{
		Reset(TArray<FAtomText>());
	}
	return FString();
}

} // namespace McpDatalog
