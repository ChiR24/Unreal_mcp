// Copyright (c) 2025 EngineWire Contributors
//
// Atoms and terms of a Soufflé program (McpSouffleParser.h): arithmetic with Souffle's precedence, constants,
// variables, functor calls.

#include "Foundation/Datalog/Souffle/McpSouffleParser.h"

namespace McpDatalog::Souffle
{
int32 FSouffleParser::Level(const FTok& Tok)
{
	if (Tok.Kind == ETok::Ident)
	{
		return Tok.Text == TEXT("lor") ? 1 : Tok.Text == TEXT("land") ? 2 : Tok.Text == TEXT("bor") ? 3 : Tok.Text == TEXT("bxor") ? 4
			 : Tok.Text == TEXT("band") ? 5 : 0;
	}
	if (Tok.Kind == ETok::Punct)
	{
		return Tok.Text == TEXT("+") || Tok.Text == TEXT("-") ? 6 : Tok.Text == TEXT("*") || Tok.Text == TEXT("/") || Tok.Text == TEXT("%") ? 7
			 : Tok.Text == TEXT("^") ? 8 : 0;
	}
	return 0;
}

bool FSouffleParser::Binary(int32 MinLevel, FTerm& Out)
{
	if (!Unary(Out))
	{
		return false;
	}
	for (;;)
	{
		const int32 L = Level(Peek());
		if (L == 0 || L <= MinLevel)
		{
			return true;
		}
		const FTok Op = Take();
		FTerm Right;
		// ^ binds to the right: 2^3^2 is 2^(3^2).
		if (!Deeper([&]() { return Binary(Op.Text == TEXT("^") ? L - 1 : L, Right); }))
		{
			return false;
		}
		FTerm Node;
		Node.Kind = FTerm::EKind::Binary;
		Node.Name = Op.Text;
		Node.Line = Op.Line;
		Node.Args.Reserve(2); // moved in: a list of them would copy the whole chain at each operator
		Node.Args.Add(MoveTemp(Out));
		Node.Args.Add(MoveTemp(Right));
		Out = MoveTemp(Node);
	}
}

bool FSouffleParser::Unary(FTerm& Out)
{
	if (IsPunct(TEXT("-")))
	{
		const int32 Line = Take().Line;
		FTerm Inner;
		if (!Deeper([&]() { return Unary(Inner); }))
		{
			return false;
		}
		if (Inner.Kind == FTerm::EKind::Number) { Inner.Int = -Inner.Int; Out = MoveTemp(Inner); return true; }
		if (Inner.Kind == FTerm::EKind::Float) { Inner.Real = -Inner.Real; Out = MoveTemp(Inner); return true; }
		Out.Kind = FTerm::EKind::Negate;
		Out.Line = Line;
		Out.Args = {MoveTemp(Inner)};
		return true;
	}
	return Primary(Out);
}

bool FSouffleParser::Primary(FTerm& Out)
{
	const FTok& Tok = Peek();
	Out.Line = Tok.Line;
	switch (Tok.Kind)
	{
	case ETok::Int:
		Out.Kind = FTerm::EKind::Number;
		Out.Int = Take().Int;
		return true;
	case ETok::Real:
		Out.Kind = FTerm::EKind::Float;
		Out.Real = Take().Real;
		return true;
	case ETok::String:
		Out.Kind = FTerm::EKind::Symbol;
		Out.Text = Take().Text;
		return true;
	default:
		break;
	}
	if (IsPunct(TEXT("(")))
	{
		++At;
		return Term(Out) && Expect(TEXT(")"));
	}
	if (IsPunct(TEXT("@")))
	{
		++At;
		FString Name;
		if (!Ident(Name))
		{
			return false;
		}
		Out.Kind = FTerm::EKind::Call;
		Out.Name = TEXT("@") + Name;
		return Args(Out.Args);
	}
	if (Tok.Kind == ETok::Ident)
	{
		const FString Name = Take().Text;
		if (Name == TEXT("_"))
		{
			Out.Kind = FTerm::EKind::Anonymous;
			return true;
		}
		if (IsPunct(TEXT("(")))
		{
			if (!TermFunctors().Contains(Name))
			{
				--At;
				return Fail(FString::Printf(TEXT("%s is not a functor (relations go in a body, not inside a term)"), *Name));
			}
			if (Name == TEXT("as"))
			{
				// as(x, float): a conversion.
				++At;
				FTerm Value;
				EType To;
				if (!Term(Value) || !Expect(TEXT(",")) || !Type(To) || !Expect(TEXT(")")))
				{
					return false;
				}
				Out.Kind = FTerm::EKind::Call;
				Out.Name = To == EType::Float ? TEXT("to_float") : To == EType::Number ? TEXT("to_number") : TEXT("to_string");
				Out.Args = {MoveTemp(Value)};
				return true;
			}
			Out.Kind = FTerm::EKind::Call;
			Out.Name = Name;
			return Args(Out.Args);
		}
		if (Level(Toks[At - 1]) > 0)
		{
			--At;
			return Fail(FString::Printf(TEXT("%s is an operator, not a value"), *Name));
		}
		Out.Kind = FTerm::EKind::Variable;
		Out.Name = Name;
		return true;
	}
	if (IsPunct(TEXT("[")))
	{
		return Fail(TEXT("records are not supported"));
	}
	return Fail(FString::Printf(TEXT("expected a value, found %s"), *Describe(Tok)));
}

bool FSouffleParser::Args(TArray<FTerm>& Out)
{
	if (!Expect(TEXT("(")))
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
		Out.Add(MoveTemp(Arg));
		if (!IsPunct(TEXT(")")) && !Expect(TEXT(",")))
		{
			return false;
		}
	}
	++At;
	return true;
}
} // namespace McpDatalog::Souffle
