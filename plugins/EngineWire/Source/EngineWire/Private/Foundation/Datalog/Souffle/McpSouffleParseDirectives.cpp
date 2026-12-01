// Copyright (c) 2025 EngineWire Contributors
//
// The statements of a Soufflé program (McpSouffleParser.h): .type, .decl, .input, .output, .printsize and .functor
// directives, and facts and rules.

#include "Foundation/Datalog/Souffle/McpSouffleParser.h"

namespace McpDatalog::Souffle
{
bool FSouffleParser::Statement()
{
	const FTok& Tok = Peek();
	if (Tok.Kind == ETok::Directive)
	{
		return Directive();
	}
	return Clause();
}

// .input a, b and .output a may carry Soufflé's IO options in parentheses; they name files, which an editor audit
// never reads, so they are skipped.
bool FSouffleParser::SkipOptions()
{
	if (!IsPunct(TEXT("(")))
	{
		return true;
	}
	int32 Depth = 0;
	do
	{
		if (Peek().Kind == ETok::End)
		{
			return Fail(TEXT("unclosed '('"));
		}
		Depth += IsPunct(TEXT("(")) ? 1 : IsPunct(TEXT(")")) ? -1 : 0;
		++At;
	} while (Depth > 0);
	return true;
}

bool FSouffleParser::Directive()
{
	const FTok Tok = Take();
	if (Tok.Text == TEXT("type"))
	{
		FString Name;
		EType Base;
		if (!Ident(Name) || !Expect(TEXT("<:")) || !Type(Base))
		{
			return Fail(TEXT(".type takes Name <: symbol, number, unsigned or float (unions and records are not supported)"));
		}
		Aliases.Add(Name, Base);
		return true;
	}
	if (Tok.Text == TEXT("decl"))
	{
		FDecl Decl;
		Decl.Line = Tok.Line;
		if (!Ident(Decl.Name) || !Expect(TEXT("(")))
		{
			return false;
		}
		while (!IsPunct(TEXT(")")))
		{
			FString Column;
			EType ColumnType;
			if (!Ident(Column) || !Expect(TEXT(":")) || !Type(ColumnType))
			{
				return false;
			}
			Decl.Columns.Add(Column);
			Decl.Types.Add(ColumnType);
			if (!IsPunct(TEXT(")")) && !Expect(TEXT(",")))
			{
				return false;
			}
		}
		++At;
		// Soufflé's storage hints (btree, brie, eqrel...) choose its data structure; the engine picks its own.
		while (Peek().Kind == ETok::Ident && (IsIdent(TEXT("btree")) || IsIdent(TEXT("brie")) || IsIdent(TEXT("inline"))))
		{
			++At;
		}
		if (Program.FindDecl(Decl.Name))
		{
			return Fail(FString::Printf(TEXT("%s is declared twice"), *Decl.Name));
		}
		Program.Decls.Add(MoveTemp(Decl));
		return true;
	}
	if (Tok.Text == TEXT("input") || Tok.Text == TEXT("output") || Tok.Text == TEXT("printsize"))
	{
		do
		{
			FString Name;
			if (!Ident(Name))
			{
				return false;
			}
			Pending.Add(Name, Tok.Text == TEXT("input"));
			PendingLine.Add(Name, Tok.Line);
		} while (IsPunct(TEXT(",")) && (++At, true));
		return SkipOptions();
	}
	if (Tok.Text == TEXT("functor"))
	{
		FFunctorDecl Decl;
		Decl.Line = Tok.Line;
		if (!Ident(Decl.Name) || !Expect(TEXT("(")))
		{
			return false;
		}
		while (!IsPunct(TEXT(")")))
		{
			// Parameters may be named (x: float) or bare types (float).
			EType Param;
			if (Peek().Kind == ETok::Ident && IsPunct(TEXT(":"), 1))
			{
				At += 2;
			}
			if (!Type(Param))
			{
				return false;
			}
			Decl.Params.Add(Param);
			if (!IsPunct(TEXT(")")) && !Expect(TEXT(",")))
			{
				return false;
			}
		}
		++At;
		if (!Expect(TEXT(":")) || !Type(Decl.Result))
		{
			return false;
		}
		if (IsIdent(TEXT("stateful")))
		{
			return Fail(TEXT("stateful functors are not supported: a functor must be a pure function of its arguments"));
		}
		Program.Functors.Add(MoveTemp(Decl));
		return true;
	}
	return Fail(FString::Printf(TEXT(".%s is not supported"), *Tok.Text));
}
} // namespace McpDatalog::Souffle
