// Copyright (c) 2025 EngineWire Contributors
//
// The parser's groups and counts (McpDatalogRegexParser.h), and a parsed pattern emitted as a Thompson program.

#include "Foundation/Datalog/Regex/McpDatalogRegexParser.h"

namespace McpDatalog::Regex
{
int32 FParser::ParseGroup()
{
	if (Peek() == TEXT('?') && !(At + 1 < Text.Len() && Text[At + 1] == TEXT(':')))
	{
		return Refuse(TEXT("(? groups other than (?: are not taken: no lookaround, flags or names"));
	}
	At += Peek() == TEXT('?') ? 2 : 0;
	++Depth;
	if (Depth > MaxDepth)
	{
		return Refuse(FString::Printf(TEXT("groups nest more than %d deep"), MaxDepth));
	}
	const int32 Inner = ParseAlt();
	--Depth;
	if (Inner != INDEX_NONE && Peek() != TEXT(')'))
	{
		return Refuse(TEXT("a ( is not closed"));
	}
	++At;
	return Inner;
}

int32 FParser::ParseAtom()
{
	const TCHAR C = Peek();
	++At;
	switch (C)
	{
	case TEXT('('): return ParseGroup();
	case TEXT('['): return ParseClass();
	case TEXT('.'): return Leaf(EInst::Any);
	case TEXT('^'): return Leaf(EInst::Bol);
	case TEXT('$'): return Leaf(EInst::Eol);
	case TEXT('*'): case TEXT('+'): case TEXT('?'): return Refuse(FString::Printf(TEXT("%c repeats nothing"), C));
	case TEXT('{'): return Refuse(TEXT("a { that is no count (write \\{)"));
	case TEXT('\\'):
	{
		const TCHAR E = Peek();
		At += IsOneOf(E, TEXT("dDwWsSbB")) ? 1 : 0;
		if (IsOneOf(E, TEXT("dDwWsS")))
		{
			return KindClass(E);
		}
		if (E == TEXT('b') || E == TEXT('B'))
		{
			return Leaf(E == TEXT('b') ? EInst::Word : EInst::NotWord);
		}
		TCHAR Out = 0;
		return Escaped(Out, false) ? Leaf(EInst::Char, Out) : INDEX_NONE;
	}
	default: return Leaf(EInst::Char, C);
	}
}

// {m}, {m,} or {m,n} after an atom (At on the brace); false when the brace holds no count.
bool FParser::ParseCount(int32& Min, int32& Max)
{
	const auto Number = [this](int32& Out)
	{
		const int32 From = At;
		for (Out = 0; FChar::IsDigit(Peek()) && Out <= MaxCount; ++At)
		{
			Out = Out * 10 + (Peek() - TEXT('0'));
		}
		return At > From;
	};
	++At;
	if (!Number(Min))
	{
		return false;
	}
	Max = Min;
	if (Peek() == TEXT(','))
	{
		++At;
		Max = Number(Max) ? Max : INDEX_NONE;
	}
	if (Peek() != TEXT('}'))
	{
		return false;
	}
	++At;
	return Min <= MaxCount && Max <= MaxCount && (Max == INDEX_NONE || Min <= Max);
}

// The count after an atom (At on it) into Min and Max; false when it is not a count.
bool FParser::ParseQuantifier(int32& Min, int32& Max)
{
	const TCHAR Q = Peek();
	if (Q == TEXT('{'))
	{
		return ParseCount(Min, Max);
	}
	++At;
	Min = Q == TEXT('+') ? 1 : 0;
	Max = Q == TEXT('?') ? 1 : INDEX_NONE;
	return true;
}

int32 FParser::ParseCat()
{
	TArray<int32> Items;
	while (Why.IsEmpty() && Peek() != 0 && Peek() != TEXT('|') && Peek() != TEXT(')'))
	{
		int32 Item = ParseAtom();
		for (bool bCounted = false; Item != INDEX_NONE && IsOneOf(Peek(), TEXT("*+?{")); bCounted = true)
		{
			int32 Min = 0;
			int32 Max = 0;
			if (bCounted)
			{
				return Refuse(TEXT("a count follows a count (a lazy ? is taken, a possessive + is not)"));
			}
			if (!ParseQuantifier(Min, Max))
			{
				return Refuse(FString::Printf(TEXT("a count is {m}, {m,} or {m,n}, m <= n <= %d (write \\{ for a brace)"), MaxCount));
			}
			At += Peek() == TEXT('?') ? 1 : 0; // lazy: the same whole match
			if (Nodes[Item].Size == 0)
			{
				continue; // it takes the empty text only, however often: counts inside counts of nothing spell out nothing
			}
			FNode Node;
			Node.Kind = FNode::EKind::Repeat;
			Node.Kids = {Item};
			Node.Min = Min;
			Node.Max = Max;
			const int64 S = Nodes[Item].Size;
			Node.Size = Min * S + (Max == INDEX_NONE ? S + 2 : int64(Max - Min) * (S + 1));
			Item = Add(MoveTemp(Node));
		}
		if (Item == INDEX_NONE)
		{
			return INDEX_NONE;
		}
		Items.Add(Item);
	}
	return Join(FNode::EKind::Cat, MoveTemp(Items));
}

int32 FParser::ParseAlt()
{
	TArray<int32> Ways = {ParseCat()};
	while (Why.IsEmpty() && Peek() == TEXT('|'))
	{
		++At;
		Ways.Add(ParseCat());
	}
	return Why.IsEmpty() ? Join(FNode::EKind::Alt, MoveTemp(Ways)) : INDEX_NONE;
}

namespace
{
void Emit(const TArray<FNode>& Nodes, int32 Index, TArray<FInst>& Out)
{
	const FNode& Node = Nodes[Index];
	if (Node.Kind == FNode::EKind::Inst)
	{
		Out.Add(Node.Inst);
	}
	else if (Node.Kind == FNode::EKind::Cat)
	{
		for (const int32 Kid : Node.Kids)
		{
			Emit(Nodes, Kid, Out);
		}
	}
	else if (Node.Kind == FNode::EKind::Alt)
	{
		TArray<int32> Jumps;
		for (int32 Way = 0; Way + 1 < Node.Kids.Num(); ++Way)
		{
			const int32 Split = Out.Add(FInst{EInst::Split, 0, Out.Num() + 1, 0});
			Emit(Nodes, Node.Kids[Way], Out);
			Jumps.Add(Out.Add(FInst{EInst::Jmp}));
			Out[Split].Y = Out.Num();
		}
		Emit(Nodes, Node.Kids.Last(), Out);
		for (const int32 Jump : Jumps)
		{
			Out[Jump].X = Out.Num();
		}
	}
	else if (Node.Kind == FNode::EKind::Repeat)
	{
		for (int32 Copy = 0; Copy < Node.Min; ++Copy)
		{
			Emit(Nodes, Node.Kids[0], Out);
		}
		// x* is a split into x then back; x{0,k} is k nested optional copies, each skipping to the end.
		const int32 Optional = Node.Max == INDEX_NONE ? 1 : Node.Max - Node.Min;
		TArray<int32> Splits;
		for (int32 Copy = 0; Copy < Optional; ++Copy)
		{
			Splits.Add(Out.Add(FInst{EInst::Split, 0, Out.Num() + 1, 0}));
			Emit(Nodes, Node.Kids[0], Out);
		}
		if (Node.Max == INDEX_NONE)
		{
			Out.Add(FInst{EInst::Jmp, 0, Splits[0], 0});
		}
		for (const int32 Split : Splits)
		{
			Out[Split].Y = Out.Num();
		}
	}
}
} // namespace

TSharedPtr<const FRegex> Compile(const FString& Pattern, FString& OutWhy)
{
	TSharedRef<FRegex> Regex = MakeShared<FRegex>();
	TArray<FNode> Nodes;
	FParser Parser{Pattern, Nodes, Regex->Classes};
	const int32 Root = Parser.ParseAlt();
	if (Parser.Why.IsEmpty() && Parser.At < Pattern.Len())
	{
		Parser.Fail(Parser.Peek() == TEXT(')') ? TEXT("a ) has no (") : TEXT("it holds a null character (write \\0)"));
	}
	if (!Parser.Why.IsEmpty() || Root == INDEX_NONE)
	{
		OutWhy = Parser.Why;
		return nullptr;
	}
	Regex->Program.Reserve(int32(Nodes[Root].Size) + 1);
	Emit(Nodes, Root, Regex->Program);
	Regex->Program.Add(FInst{EInst::Match});
	return Regex;
}
} // namespace McpDatalog::Regex
