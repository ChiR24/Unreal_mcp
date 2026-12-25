// Copyright (c) 2025 EngineWire Contributors
//
// The Soufflé dialect's lexer and recursive-descent parser (McpSouffleAst.h). Supported: .decl (column types
// symbol, number, unsigned and float, and .type aliases of them), .input, .output, .functor, facts, rules with ;
// alternatives (each becomes its own rule), ! negation, comparisons, contains and match, assignments, count, sum, min,
// max and mean aggregates over an atom or a { body }, arithmetic with Soufflé's precedence, the intrinsic functors cat,
// strlen, substr, to_number, to_string, to_float, ord, min, max, lower and upper (the last two are EngineWire's), and
// @native functors. Not supported (refused with the line): records, ADTs, components, choice domains, subsumption,
// multiple heads.

#include "Foundation/Datalog/Souffle/McpSouffleParser.h"
#include "Misc/ScopeExit.h"

namespace McpDatalog::Souffle
{
const TCHAR* TypeName(EType Type)
{
	return Type == EType::Symbol ? TEXT("symbol") : Type == EType::Number ? TEXT("number") : TEXT("float");
}

bool Parse(const FString& Source, FProgram& Out, FString& OutError)
{
	Out = FProgram();
	TArray<FTok> Toks;
	if (!Lex(Source, Toks, OutError))
	{
		return false;
	}
	FSouffleParser Parser(Toks, Out);
	return Parser.Run(OutError);
}

bool FSouffleParser::Run(FString& OutError)
{
	while (Peek().Kind != ETok::End)
	{
		if (!Statement())
		{
			OutError = Error;
			return false;
		}
	}
	return Check(OutError);
}

bool FSouffleParser::Fail(const FString& What)
{
	if (Error.IsEmpty())
	{
		Error = FString::Printf(TEXT("line %d: %s"), Peek().Line, *What);
	}
	return false;
}

bool FSouffleParser::Deeper(TFunctionRef<bool()> Inner)
{
	++Nesting;
	ON_SCOPE_EXIT { --Nesting; };
	// mcp-cap: input (refused with the line and the limit)
	return Nesting > MaxDepth ? Fail(FString::Printf(TEXT("it nests more than %d deep"), MaxDepth)) : Inner();
}

bool FSouffleParser::Spell(int64 Literals)
{
	Spelled += Literals;
	// mcp-cap: input (refused with the line and what to write instead)
	return Spelled <= MaxSpelled || Fail(FString::Printf(TEXT("its ( ; ) alternatives multiply to more than %lld literals: derive each group into a relation of its own"), static_cast<int64>(MaxSpelled)));
}

FString FSouffleParser::Describe(const FTok& Tok)
{
	switch (Tok.Kind)
	{
	case ETok::End: return TEXT("the end of the program");
	case ETok::String: return FString::Printf(TEXT("\"%s\""), *Tok.Text);
	case ETok::Int: return FString::Printf(TEXT("%lld"), Tok.Int);
	case ETok::Real: return FString::Printf(TEXT("%g"), Tok.Real);
	case ETok::Directive: return TEXT(".") + Tok.Text;
	default: return FString::Printf(TEXT("'%s'"), *Tok.Text);
	}
}

bool FSouffleParser::Expect(const TCHAR* P)
{
	if (!IsPunct(P))
	{
		return Fail(FString::Printf(TEXT("expected '%s', found %s"), P, *Describe(Peek())));
	}
	++At;
	return true;
}

bool FSouffleParser::Ident(FString& OutName)
{
	if (Peek().Kind != ETok::Ident)
	{
		return Fail(FString::Printf(TEXT("expected a name, found %s"), *Describe(Peek())));
	}
	OutName = Take().Text;
	return true;
}

bool FSouffleParser::Type(EType& OutType)
{
	FString Name;
	if (!Ident(Name))
	{
		return false;
	}
	if (Name == TEXT("symbol")) OutType = EType::Symbol;
	else if (Name == TEXT("number") || Name == TEXT("unsigned")) OutType = EType::Number;
	else if (Name == TEXT("float")) OutType = EType::Float;
	else if (const EType* Alias = Aliases.Find(Name)) OutType = *Alias;
	else
	{
		--At;
		return Fail(FString::Printf(TEXT("%s is not a type (symbol, number, unsigned, float, or a .type)"), *Name));
	}
	return true;
}

// Every relation used is declared with its arity; .input and .output name declared relations.
bool FSouffleParser::Check(FString& OutError)
{
	for (const TPair<FString, bool>& Each : Pending)
	{
		FDecl* Decl = Program.Decls.FindByPredicate([&Each](const FDecl& D) { return D.Name == Each.Key; });
		if (!Decl)
		{
			OutError = FString::Printf(TEXT("line %d: .%s names %s, which is not declared"), PendingLine[Each.Key], Each.Value ? TEXT("input") : TEXT("output"), *Each.Key);
			return false;
		}
		(Each.Value ? Decl->bInput : Decl->bOutput) = true;
	}
	TFunction<bool(const FString&, int32, int32)> Known = [this, &OutError](const FString& Name, int32 Arity, int32 Line)
	{
		const FDecl* Decl = Program.FindDecl(Name);
		if (!Decl)
		{
			OutError = FString::Printf(TEXT("line %d: %s is not declared (.decl %s(...))"), Line, *Name, *Name);
			return false;
		}
		if (Decl->Columns.Num() != Arity)
		{
			OutError = FString::Printf(TEXT("line %d: %s has %d columns, used with %d"), Line, *Name, Decl->Columns.Num(), Arity);
			return false;
		}
		return true;
	};
	TFunction<bool(const TArray<FLiteral>&)> Body = [&](const TArray<FLiteral>& Literals)
	{
		for (const FLiteral& L : Literals)
		{
			if ((L.Kind == FLiteral::EKind::Atom || L.Kind == FLiteral::EKind::Negated) && !Known(L.Relation, L.Args.Num(), L.Line))
			{
				return false;
			}
			if (L.Kind == FLiteral::EKind::Aggregate && !Body(L.Body))
			{
				return false;
			}
		}
		return true;
	};
	for (const FRule& Rule : Program.Rules)
	{
		if (!Known(Rule.Head, Rule.HeadArgs.Num(), Rule.Line) || !Body(Rule.Body))
		{
			return false;
		}
	}
	return true;
}
} // namespace McpDatalog::Souffle
