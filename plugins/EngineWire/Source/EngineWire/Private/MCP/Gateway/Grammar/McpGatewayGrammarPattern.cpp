// A string's pattern as GBNF (see McpGatewayGrammarPattern.h).

#include "MCP/Gateway/Grammar/McpGatewayGrammarPattern.h"

namespace McpGatewayGrammar
{
namespace Detail
{
namespace
{
constexpr int32 MaxRepeat = 256;

struct FRange
{
	TCHAR From;
	TCHAR To;
};

const TArray<FRange> DigitRange = {{TEXT('0'), TEXT('9')}};
const TArray<FRange> Word = {{TEXT('a'), TEXT('z')}, {TEXT('A'), TEXT('Z')}, {TEXT('0'), TEXT('9')}, {TEXT('_'), TEXT('_')}};
const TArray<FRange> Space = {{TEXT(' '), TEXT(' ')}};
const TCHAR* const SpaceEscapes = TEXT("tnrf");

// A character inside a GBNF class: the ones a class gives meaning to as \xHH.
FString ClassChar(TCHAR Ch)
{
	if (Ch == TEXT('\\') || Ch == TEXT(']') || Ch == TEXT('^') || Ch == TEXT('-') || Ch == TEXT('[')) return FString::Printf(TEXT("\\x%02X"), Ch);
	return FString::Chr(Ch);
}

FString ClassText(const TArray<FRange>& Ranges)
{
	FString Out;
	for (const FRange& Each : Ranges)
	{
		if (Each.To < 0x20) continue;
		const TCHAR From = FMath::Max<TCHAR>(Each.From, 0x20);
		Out += From == Each.To ? ClassChar(From) : ClassChar(From) + TEXT("-") + ClassChar(Each.To);
	}
	return Out;
}

bool Listed(const TArray<FRange>& Ranges, TCHAR Ch)
{
	return Ranges.ContainsByPredicate([Ch](const FRange& Each) { return Each.From <= Ch && Ch <= Each.To; });
}

// The listed characters as JSON text: a class, a quote and a backslash spelled escaped, and control characters by the
// escape letters given. Empty when nothing is left.
FString Positive(const TArray<FRange>& Ranges, const FString& EscapeLetters)
{
	TArray<FString> Parts;
	TArray<FRange> Plain;
	for (const FRange& Each : Ranges)
	{
		TCHAR From = Each.From;
		for (const TCHAR Special : {TCHAR(0x22), TCHAR(0x5C)})
		{
			if (From > Special || Special > Each.To) continue;
			if (From < Special) Plain.Add({From, TCHAR(Special - 1)});
			Parts.Add(Special == 0x22 ? FString(TEXT("\"\\\\\\\"\"")) : FString(TEXT("\"\\\\\\\\\"")));
			From = TCHAR(Special + 1);
		}
		if (From <= Each.To) Plain.Add({From, Each.To});
	}
	const FString Class = ClassText(Plain);
	if (!Class.IsEmpty()) Parts.Insert(TEXT("[") + Class + TEXT("]"), 0);
	for (const TCHAR Letter : EscapeLetters) Parts.Add(FString::Printf(TEXT("\"\\\\%c\""), Letter));
	if (Parts.Num() == 0) return FString();
	return Parts.Num() == 1 ? Parts[0] : TEXT("(") + FString::Join(Parts, TEXT(" | ")) + TEXT(")");
}

// Any JSON string character but the listed ones and the control characters named by ExcludedEscapes.
FString Negative(const TArray<FRange>& Ranges, const FString& ExcludedEscapes)
{
	FString Letters;
	if (!Listed(Ranges, TEXT('"'))) Letters += TEXT("\"");
	if (!Listed(Ranges, TEXT('\\'))) Letters += TEXT("\\\\");
	if (!Listed(Ranges, TEXT('/'))) Letters += TEXT("/");
	for (const TCHAR Letter : FString(TEXT("bfnrt"))) if (!ExcludedEscapes.Contains(FString::Chr(Letter))) Letters.AppendChar(Letter);
	const FString Escapes = (Letters.IsEmpty() ? FString() : TEXT("[") + Letters + TEXT("] | ")) + TEXT("\"u\" [0-9a-fA-F]{4}");
	return FString::Printf(TEXT("([^%s\"\\\\\\x7F\\x00-\\x1F] | \"\\\\\" (%s))"), *ClassText(Ranges), *Escapes);
}

// A recursive-descent reader of the covered regex syntax; bFailed once it meets anything else.
struct FReader
{
	const FString& S;
	int32 At = 0;
	bool bFailed = false;

	TCHAR Peek() const { return At < S.Len() ? S[At] : TCHAR(0); }
	bool Done() const { return At >= S.Len(); }
	FString Fail() { bFailed = true; return FString(); }

	FString Alternation()
	{
		TArray<FString> Alternatives = {Sequence()};
		while (!bFailed && Peek() == TEXT('|')) { ++At; Alternatives.Add(Sequence()); }
		if (Alternatives.Num() == 1) return Alternatives[0];
		for (FString& Each : Alternatives) if (Each.IsEmpty()) Each = TEXT("\"\"");
		return TEXT("(") + FString::Join(Alternatives, TEXT(" | ")) + TEXT(")");
	}

	FString Sequence()
	{
		TArray<FString> Items;
		while (!bFailed && !Done() && Peek() != TEXT('|') && Peek() != TEXT(')')) Items.Add(Quantified(Atom()));
		return FString::Join(Items, TEXT(" "));
	}

	bool ReadCount(int32& Out)
	{
		const int32 Start = At;
		while (FChar::IsDigit(Peek())) ++At;
		if (At == Start || At - Start > 4) return false;
		Out = FCString::Atoi(*S.Mid(Start, At - Start));
		return Out <= MaxRepeat;
	}

	FString Quantified(const FString& Atom)
	{
		if (bFailed) return FString();
		FString Suffix;
		const TCHAR Ch = Peek();
		if (Ch == TEXT('*') || Ch == TEXT('+') || Ch == TEXT('?')) { ++At; Suffix = FString::Chr(Ch); }
		else if (Ch == TEXT('{'))
		{
			++At;
			int32 Low = 0, High = -1;
			if (!ReadCount(Low)) return Fail();
			const bool bComma = Peek() == TEXT(',');
			if (bComma && (++At, Peek() != TEXT('}')) && !ReadCount(High)) return Fail();
			if (Peek() != TEXT('}') || (High >= 0 && High < Low)) return Fail();
			++At;
			Suffix = !bComma ? FString::Printf(TEXT("{%d}"), Low) : High < 0 ? FString::Printf(TEXT("{%d,}"), Low) : FString::Printf(TEXT("{%d,%d}"), Low, High);
		}
		if (Suffix.IsEmpty()) return Atom;
		if (Peek() == TEXT('?')) ++At;  // lazy: the same strings
		const TCHAR Next = Peek();
		if (Next == TEXT('*') || Next == TEXT('+') || Next == TEXT('?') || Next == TEXT('{')) return Fail();
		return (Atom.StartsWith(TEXT("(")) && Atom.EndsWith(TEXT(")")) ? Atom : TEXT("(") + Atom + TEXT(")")) + Suffix;
	}

	FString Atom()
	{
		const TCHAR Ch = S[At++];
		if (Ch == TEXT('('))
		{
			if (Peek() == TEXT('?') && At + 1 < S.Len() && S[At + 1] == TEXT(':')) At += 2;
			else if (Peek() == TEXT('?')) return Fail();
			const FString Body = Alternation();
			if (bFailed || Peek() != TEXT(')')) return Fail();
			++At;
			return TEXT("(") + (Body.IsEmpty() ? FString(TEXT("\"\"")) : Body) + TEXT(")");
		}
		if (Ch == TEXT('[')) return Class();
		if (Ch == TEXT('.')) return TEXT("char");
		if (Ch == TEXT('\\')) return Escape();
		if (Ch == TEXT('^') || Ch == TEXT('$') || Ch == TEXT('*') || Ch == TEXT('+') || Ch == TEXT('?') || Ch == TEXT('{')) return Fail();
		return Positive({{Ch, Ch}}, FString());
	}

	FString Escape()
	{
		if (Done()) return Fail();
		const TCHAR Ch = S[At++];
		if (Ch == TEXT('d')) return Positive(DigitRange, FString());
		if (Ch == TEXT('w')) return Positive(Word, FString());
		if (Ch == TEXT('s')) return Positive(Space, SpaceEscapes);
		if (Ch == TEXT('D')) return Negative(DigitRange, FString());
		if (Ch == TEXT('W')) return Negative(Word, FString());
		if (Ch == TEXT('S')) return Negative(Space, SpaceEscapes);
		if (Ch == TEXT('t') || Ch == TEXT('n') || Ch == TEXT('r') || Ch == TEXT('f')) return Positive({}, FString::Chr(Ch));
		if (FChar::IsAlnum(Ch)) return Fail();
		return Positive({{Ch, Ch}}, FString());
	}

	// One class member's character (an escape gives a literal), or false for a shorthand added straight to Ranges.
	bool Member(TArray<FRange>& Ranges, FString& Escapes, TCHAR& Out)
	{
		Out = S[At++];
		if (Out != TEXT('\\')) return true;
		if (Done()) { bFailed = true; return false; }
		const TCHAR Ch = S[At++];
		if (Ch == TEXT('d')) { Ranges.Append(DigitRange); return false; }
		if (Ch == TEXT('w')) { Ranges.Append(Word); return false; }
		if (Ch == TEXT('s')) { Ranges.Append(Space); Escapes += SpaceEscapes; return false; }
		if (Ch == TEXT('t') || Ch == TEXT('n') || Ch == TEXT('r') || Ch == TEXT('f')) { Escapes.AppendChar(Ch); return false; }
		if (FChar::IsAlnum(Ch)) { bFailed = true; return false; }
		Out = Ch;
		return true;
	}

	FString Class()
	{
		const bool bNegated = Peek() == TEXT('^');
		if (bNegated) ++At;
		TArray<FRange> Ranges;
		FString Escapes;
		for (bool bFirst = true; ; bFirst = false)
		{
			if (Done()) return Fail();
			if (Peek() == TEXT(']') && !bFirst) { ++At; break; }
			TCHAR From = 0;
			if (!Member(Ranges, Escapes, From)) { if (bFailed) return FString(); continue; }
			if (Peek() == TEXT('-') && At + 1 < S.Len() && S[At + 1] != TEXT(']'))
			{
				++At;
				TCHAR To = 0;
				if (!Member(Ranges, Escapes, To) || To < From) return Fail();
				Ranges.Add({From, To});
			}
			else
			{
				Ranges.Add({From, From});
			}
		}
		if (bNegated) return Negative(Ranges, Escapes);
		const FString Out = Positive(Ranges, Escapes);
		return Out.IsEmpty() ? Fail() : Out;
	}
};
} // namespace

FString PatternString(const FString& Pattern)
{
	const bool bStart = Pattern.StartsWith(TEXT("^"));
	const bool bEnd = Pattern.EndsWith(TEXT("$")) && !Pattern.EndsWith(TEXT("\\$"));
	const FString Core = Pattern.Mid(bStart ? 1 : 0, Pattern.Len() - (bStart ? 1 : 0) - (bEnd ? 1 : 0));
	FReader Reader{Core};
	const FString Body = Reader.Alternation();
	if (Reader.bFailed || !Reader.Done()) return FString();
	TArray<FString> Parts = {TEXT("\"\\\"\"")};
	if (!bStart) Parts.Add(TEXT("char*"));
	if (!Body.IsEmpty()) Parts.Add(TEXT("(") + Body + TEXT(")"));
	if (!bEnd) Parts.Add(TEXT("char*"));
	Parts.Add(TEXT("\"\\\"\""));
	return FString::Join(Parts, TEXT(" "));
}
} // namespace Detail
} // namespace McpGatewayGrammar
