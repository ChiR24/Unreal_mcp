// Copyright (c) 2025 EngineWire Contributors
//
// Reading terms (Public/McpEGraph.h): the s-expression grammar of FMcpTerm::Parse, with numbers, symbols, quoted
// atoms and operators applied to children.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphDetail.h"

#include <limits>

namespace McpEGraphDetail
{
namespace
{
// [+-] digits [. digits] [e [+-] digits], with at least one digit before the exponent.
bool IsDecimal(const FString& Token)
{
	int32 At = 0;
	const int32 Len = Token.Len();
	if (At < Len && (Token[At] == TEXT('-') || Token[At] == TEXT('+')))
	{
		++At;
	}
	int32 Digits = 0;
	while (At < Len && FChar::IsDigit(Token[At]))
	{
		++At;
		++Digits;
	}
	if (At < Len && Token[At] == TEXT('.'))
	{
		++At;
		while (At < Len && FChar::IsDigit(Token[At]))
		{
			++At;
			++Digits;
		}
	}
	if (Digits == 0)
	{
		return false;
	}
	if (At < Len && (Token[At] == TEXT('e') || Token[At] == TEXT('E')))
	{
		++At;
		if (At < Len && (Token[At] == TEXT('-') || Token[At] == TEXT('+')))
		{
			++At;
		}
		int32 Exponent = 0;
		while (At < Len && FChar::IsDigit(Token[At]))
		{
			++At;
			++Exponent;
		}
		if (Exponent == 0)
		{
			return false;
		}
	}
	return At == Len;
}
} // namespace

bool IsNumberText(const FString& Token)
{
	return IsDecimal(Token) || Token == TEXT("inf") || Token == TEXT("-inf") || Token == TEXT("nan") || Token == TEXT("-nan");
}

double ReadNumber(const FString& Token)
{
	if (Token == TEXT("inf") || Token == TEXT("-inf"))
	{
		const double Infinite = std::numeric_limits<double>::infinity();
		return Token[0] == TEXT('-') ? -Infinite : Infinite;
	}
	if (Token == TEXT("nan") || Token == TEXT("-nan"))
	{
		const double NaN = std::numeric_limits<double>::quiet_NaN();
		return Token[0] == TEXT('-') ? -NaN : NaN;
	}
	return FCString::Atod(*Token);
}
} // namespace McpEGraphDetail

namespace McpEGraphTermParseDetail
{
struct FReader
{
	const FString& Text;
	int32 At = 0;
	FString Error;

	void Skip()
	{
		while (At < Text.Len() && FChar::IsWhitespace(Text[At]))
		{
			++At;
		}
	}

	bool Token(FString& Out, bool& bQuoted)
	{
		Skip();
		bQuoted = false;
		Out.Reset();
		if (At >= Text.Len())
		{
			Error = TEXT("the text ended where a term was expected");
			return false;
		}
		if (Text[At] == TEXT('"'))
		{
			bQuoted = true;
			++At;
			while (At < Text.Len() && Text[At] != TEXT('"'))
			{
				if (Text[At] == TEXT('\\') && At + 1 < Text.Len())
				{
					++At;
				}
				Out.AppendChar(Text[At++]);
			}
			if (At >= Text.Len())
			{
				Error = TEXT("a quoted symbol is not closed");
				return false;
			}
			++At;
			return true;
		}
		while (At < Text.Len() && !FChar::IsWhitespace(Text[At]) && Text[At] != TEXT('(') && Text[At] != TEXT(')'))
		{
			Out.AppendChar(Text[At++]);
		}
		if (Out.IsEmpty())
		{
			Error = FString::Printf(TEXT("unexpected '%c' at %d"), Text[At], At);
			return false;
		}
		return true;
	}

	bool Term(FMcpTerm& Out)
	{
		Skip();
		if (At >= Text.Len())
		{
			Error = TEXT("the text ended where a term was expected");
			return false;
		}
		if (Text[At] == TEXT('('))
		{
			++At;
			FString Head;
			bool bQuoted = false;
			if (!Token(Head, bQuoted))
			{
				return false;
			}
			if (bQuoted)
			{
				Error = TEXT("an operator cannot be a quoted symbol");
				return false;
			}
			Out = FMcpTerm();
			Out.Op = FName(*Head);
			for (;;)
			{
				Skip();
				if (At >= Text.Len())
				{
					Error = FString::Printf(TEXT("(%s is not closed"), *Head);
					return false;
				}
				if (Text[At] == TEXT(')'))
				{
					++At;
					break;
				}
				FMcpTerm Child;
				if (!Term(Child))
				{
					return false;
				}
				Out.Children.Add(MoveTemp(Child));
			}
			// (Num 3) and (Sym name) are the leaf forms spelled out.
			if (Out.Op == FMcpTerm::NumOp() && Out.Children.Num() == 1 && Out.Children[0].IsNum())
			{
				Out = FMcpTerm::Num(Out.Children[0].Value);
			}
			else if (Out.Op == FMcpTerm::SymOp() && Out.Children.Num() == 1 && Out.Children[0].IsSym())
			{
				Out = FMcpTerm::Sym(Out.Children[0].Atom);
			}
			return true;
		}
		if (Text[At] == TEXT(')'))
		{
			Error = FString::Printf(TEXT("unexpected ')' at %d"), At);
			return false;
		}
		FString Leaf;
		bool bQuoted = false;
		if (!Token(Leaf, bQuoted))
		{
			return false;
		}
		Out = !bQuoted && McpEGraphDetail::IsNumberText(Leaf) ? FMcpTerm::Num(McpEGraphDetail::ReadNumber(Leaf)) : FMcpTerm::Sym(FName(*Leaf));
		return true;
	}
};
} // namespace McpEGraphTermParseDetail

bool FMcpTerm::Parse(const FString& Text, FMcpTerm& Out, FString& OutError)
{
	McpEGraphTermParseDetail::FReader Reader{Text};
	if (!Reader.Term(Out))
	{
		OutError = Reader.Error;
		return false;
	}
	Reader.Skip();
	if (Reader.At != Text.Len())
	{
		OutError = FString::Printf(TEXT("text follows the term at %d"), Reader.At);
		return false;
	}
	return true;
}
