// Copyright (c) 2025 EngineWire Contributors
//
// Running a compiled pattern (McpDatalogRegex.h) over a text: Pike's VM, every state alive at a position at once,
// each state at most once per position, so the work is at most the states times the characters (a class also spends by
// the ranges it holds). And a plain search for a part of a text, linear too.

#include "Foundation/Datalog/Regex/McpDatalogRegex.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpDatalog::Regex
{
namespace
{
bool IsWord(TCHAR C)
{
	return FChar::IsAlnum(C) || C == TEXT('_');
}

bool OfKind(TCHAR Kind, TCHAR C)
{
	const TCHAR Lower = FChar::ToLower(Kind);
	const bool bIn = Lower == TEXT('d') ? FChar::IsDigit(C) : Lower == TEXT('w') ? IsWord(C) : FChar::IsWhitespace(C);
	return FChar::IsUpper(Kind) ? !bIn : bIn;
}

// Whether I takes C. A class looks through all it holds, one from Work for every 16 of it.
bool Takes(const FRegex& Regex, const FInst& I, TCHAR C, int64& Work)
{
	switch (I.Op)
	{
	case EInst::Char: return C == I.Ch;
	case EInst::Any: return C != TEXT('\n') && C != TEXT('\r');
	case EInst::Class:
	{
		const FClass& Class = Regex.Classes[I.X];
		Work -= (Class.Ranges.Num() + Class.Kinds.Num()) / 16;
		bool bIn = false;
		for (const TPair<TCHAR, TCHAR>& Range : Class.Ranges)
		{
			bIn = bIn || (C >= Range.Key && C <= Range.Value);
		}
		for (const TCHAR Kind : Class.Kinds)
		{
			bIn = bIn || OfKind(Kind, C);
		}
		return bIn != Class.bNegated;
	}
	default: return false;
	}
}

struct FRun
{
	const FRegex& Regex;
	const FString& Text;
	int64& Work;
	TArray<int32> Stack;
	TArray<int32> Seen; // the position each state was last reached at

	// Pc and every state it reaches without reading a character, at Pos, into List; false when Work runs out.
	bool Reach(TArray<int32>& List, int32 Pc, int32 Pos)
	{
		const int32 Len = Text.Len();
		const bool bWordBefore = Pos > 0 && IsWord(Text[Pos - 1]);
		const bool bWordAfter = Pos < Len && IsWord(Text[Pos]);
		Stack.Reset();
		Stack.Add(Pc);
		while (Stack.Num() > 0)
		{
			const int32 At = Stack.Pop(MCP_DISALLOW_SHRINKING);
			if (Seen[At] == Pos)
			{
				continue;
			}
			Seen[At] = Pos;
			--Work;
			if (Work < 0)
			{
				return false;
			}
			const FInst& I = Regex.Program[At];
			const bool bThrough = (I.Op == EInst::Bol && Pos == 0) || (I.Op == EInst::Eol && Pos == Len)
				|| (I.Op == EInst::Word && bWordBefore != bWordAfter) || (I.Op == EInst::NotWord && bWordBefore == bWordAfter);
			switch (I.Op)
			{
			case EInst::Jmp: Stack.Add(I.X); break;
			case EInst::Split: Stack.Add(I.Y); Stack.Add(I.X); break;
			case EInst::Bol: case EInst::Eol: case EInst::Word: case EInst::NotWord:
				if (bThrough) Stack.Add(At + 1);
				break;
			default: List.Add(At);
			}
		}
		return true;
	}
};
} // namespace

bool Matches(const FRegex& Regex, const FString& Text, int64& Work)
{
	const int32 Len = Text.Len();
	FRun Run{Regex, Text, Work};
	Run.Seen.Init(INDEX_NONE, Regex.Program.Num());
	Work -= 1 + Regex.Program.Num() / 16; // the marks set out
	TArray<int32> Now, Next;
	if (Work < 0 || !Run.Reach(Now, 0, 0))
	{
		return false;
	}
	for (int32 Pos = 0; Now.Num() > 0; ++Pos)
	{
		Next.Reset();
		for (const int32 At : Now)
		{
			const FInst& I = Regex.Program[At];
			if (I.Op == EInst::Match && Pos == Len)
			{
				return true;
			}
			const bool bTakes = Pos < Len && Takes(Regex, I, Text[Pos], Work);
			if (Work < 0 || (bTakes && !Run.Reach(Next, At + 1, Pos + 1)))
			{
				return false;
			}
		}
		if (Pos == Len)
		{
			return false;
		}
		Swap(Now, Next);
	}
	return false;
}
bool Contains(const FString& Text, const FString& Part, int64& Work)
{
	const int32 N = Text.Len();
	const int32 M = Part.Len();
	Work -= 1 + (int64(N) + M) / 16;
	if (Work < 0 || M > N)
	{
		return false;
	}
	if (M == 0)
	{
		return true;
	}
	// Back[I]: the longest proper prefix of Part that ends Part[0..I] too, where a mismatch after I resumes.
	TArray<int32, TInlineAllocator<64>> Back;
	Back.SetNumZeroed(M);
	for (int32 I = 1, K = 0; I < M; ++I)
	{
		while (K > 0 && Part[I] != Part[K])
		{
			K = Back[K - 1];
		}
		K += Part[I] == Part[K] ? 1 : 0;
		Back[I] = K;
	}
	for (int32 I = 0, K = 0; I < N; ++I)
	{
		while (K > 0 && Text[I] != Part[K])
		{
			K = Back[K - 1];
		}
		K += Text[I] == Part[K] ? 1 : 0;
		if (K == M)
		{
			return true;
		}
	}
	return false;
}
} // namespace McpDatalog::Regex
