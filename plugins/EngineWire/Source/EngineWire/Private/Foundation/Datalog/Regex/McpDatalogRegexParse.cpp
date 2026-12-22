// Copyright (c) 2025 EngineWire Contributors
//
// The parser's characters and classes (McpDatalogRegexParser.h): nodes added under MaxStates, escapes, [...].

#include "Foundation/Datalog/Regex/McpDatalogRegexParser.h"

namespace McpDatalog::Regex
{
namespace
{
int32 HexValue(TCHAR C)
{
	return FChar::IsDigit(C) ? C - TEXT('0') : FChar::ToLower(C) - TEXT('a') + 10;
}
} // namespace

bool IsOneOf(TCHAR C, const TCHAR* Set)
{
	return C != 0 && FCString::Strchr(Set, C) != nullptr;
}

bool FParser::Fail(const FString& Reason)
{
	if (Why.IsEmpty())
	{
		Why = Reason;
	}
	return false;
}

int32 FParser::Refuse(const FString& Reason)
{
	Fail(Reason);
	return INDEX_NONE;
}

int32 FParser::Add(FNode Node)
{
	// mcp-cap: input (a pattern past it does not compile: the rule or condition is refused with why)
	if (Node.Size > MaxStates)
	{
		return Refuse(FString::Printf(TEXT("it spells out to more than %d states (its counts multiply)"), MaxStates));
	}
	return Nodes.Add(MoveTemp(Node));
}

int32 FParser::Leaf(EInst Op, TCHAR Ch, int32 X)
{
	FNode Node;
	Node.Kind = FNode::EKind::Inst;
	Node.Inst = FInst{Op, Ch, X, 0};
	Node.Size = 1;
	return Add(MoveTemp(Node));
}

int32 FParser::Join(FNode::EKind Kind, TArray<int32> Kids)
{
	if (Kids.Num() == 1)
	{
		return Kids[0];
	}
	FNode Node;
	Node.Kind = Kids.Num() == 0 ? FNode::EKind::Empty : Kind;
	for (const int32 Kid : Kids)
	{
		Node.Size += Nodes[Kid].Size;
	}
	Node.Size += Kind == FNode::EKind::Alt ? 2 * (Kids.Num() - 1) : 0;
	Node.Kids = MoveTemp(Kids);
	return Add(MoveTemp(Node));
}

int32 FParser::KindClass(TCHAR Kind)
{
	FClass Class;
	Class.Kinds.Add(Kind);
	return Leaf(EInst::Class, 0, Classes.Add(MoveTemp(Class)));
}

// One escaped character after a backslash (\t, \x41, \.); false for a letter or digit it does not take.
bool FParser::Escaped(TCHAR& Out, bool bInClass)
{
	const TCHAR C = Peek();
	++At;
	const int32 Hex = C == TEXT('x') ? 2 : C == TEXT('u') ? 4 : 0;
	if (Hex > 0)
	{
		uint32 Code = 0;
		for (int32 Digit = 0; Digit < Hex; ++Digit, ++At)
		{
			if (!FChar::IsHexDigit(Peek()))
			{
				return Fail(FString::Printf(TEXT("\\%c takes %d hex digits"), C, Hex));
			}
			Code = Code * 16 + uint32(HexValue(Peek()));
		}
		Out = TCHAR(Code);
		return true;
	}
	const TCHAR* const Plain = TEXT("tnrfv0");
	const TCHAR* const Means = TEXT("\t\n\r\f\v");
	for (int32 Index = 0; Plain[Index]; ++Index)
	{
		if (C == Plain[Index])
		{
			Out = Index < 5 ? Means[Index] : TCHAR(0);
			return true;
		}
	}
	if (bInClass && C == TEXT('b'))
	{
		Out = TCHAR(8);
		return true;
	}
	if (C == 0 || FChar::IsAlnum(C))
	{
		return Fail(C == 0 ? FString(TEXT("it ends in a lone backslash"))
			: FChar::IsDigit(C) ? FString(TEXT("a backreference is not taken (a match is held to the text in one pass)"))
			: FString::Printf(TEXT("\\%c is not taken"), C));
	}
	Out = C;
	return true;
}

int32 FParser::ParseClass()
{
	FClass Class;
	Class.bNegated = Peek() == TEXT('^');
	At += Class.bNegated ? 1 : 0;
	for (bool bFirst = true; Peek() != TEXT(']') || bFirst; bFirst = false)
	{
		TCHAR Lo = Peek();
		if (Lo == 0 || Lo == TEXT('['))
		{
			return Refuse(Lo == 0 ? TEXT("a [ is not closed") : TEXT("[ inside a class is not taken (write \\[)"));
		}
		++At;
		if (Lo == TEXT('\\') && IsOneOf(Peek(), TEXT("dDwWsS")))
		{
			Class.Kinds.Add(Peek());
			++At;
			continue;
		}
		if (Lo == TEXT('\\') && !Escaped(Lo, true))
		{
			return INDEX_NONE;
		}
		TCHAR Hi = Lo;
		if (Peek() == TEXT('-') && At + 1 < Text.Len() && Text[At + 1] != TEXT(']'))
		{
			Hi = Text[At + 1];
			At += 2;
			if (Hi == TEXT('\\') && !Escaped(Hi, true))
			{
				return INDEX_NONE;
			}
			if (Hi < Lo)
			{
				return Refuse(FString::Printf(TEXT("the range %c-%c runs backwards"), Lo, Hi));
			}
		}
		Class.Ranges.Add({Lo, Hi});
	}
	++At;
	return Leaf(EInst::Class, 0, Classes.Add(MoveTemp(Class)));
}
} // namespace McpDatalog::Regex
