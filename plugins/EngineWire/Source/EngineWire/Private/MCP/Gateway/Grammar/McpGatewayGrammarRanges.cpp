// Numeric ranges as GBNF (see McpGatewayGrammarRanges.h).

#include "MCP/Gateway/Grammar/McpGatewayGrammarRanges.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace McpGatewayGrammar
{
namespace Detail
{
namespace
{
// An unbounded integer part takes at most this many digits, as the shared uint rule does.
constexpr int32 MaxDigits = 16;

// A non-negative decimal: Int without leading zeros ("0" for zero), Frac without trailing zeros.
struct FDecimal
{
	FString Int = TEXT("0");
	FString Frac;
};

FString Lit(const FString& Digits) { return Digits.IsEmpty() ? FString() : TEXT("\"") + Digits + TEXT("\""); }
FString Lit(TCHAR Digit) { return Lit(FString::Chr(Digit)); }
FString Class(TCHAR From, TCHAR To) { return From == To ? Lit(From) : FString::Printf(TEXT("[%c-%c]"), From, To); }
FString AnyDigits(int32 Count) { return Count == 0 ? FString() : Count == 1 ? FString(TEXT("[0-9]")) : FString::Printf(TEXT("[0-9]{%d}"), Count); }

FString Seq(std::initializer_list<FString> Parts)
{
	FString Out;
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty()) continue;
		Out += (Out.IsEmpty() ? TEXT("") : TEXT(" ")) + Part;
	}
	return Out;
}

FString Alt(const TArray<FString>& Alternatives)
{
	TArray<FString> Kept;
	for (const FString& Each : Alternatives) if (!Each.IsEmpty()) Kept.Add(Each);
	return Kept.Num() == 1 ? Kept[0] : TEXT("(") + FString::Join(Kept, TEXT(" | ")) + TEXT(")");
}

FString Repeat(TCHAR Digit, int32 Count) { return FString::ChrN(Count, Digit); }

// The shortest decimal text that reads back as Value, without an exponent.
FDecimal ToDecimal(double Value)
{
	char Buffer[64] = {};
	for (int32 Precision = 1; Precision <= 17; ++Precision)
	{
		std::snprintf(Buffer, sizeof(Buffer), "%.*e", Precision - 1, Value);
		if (std::strtod(Buffer, nullptr) == Value) break;
	}
	// Buffer is d.ddde[+-]x: the digits, then where the point goes.
	FString Digits;
	int32 Exponent = 0;
	for (const char* At = Buffer; *At; ++At)
	{
		if (*At >= '0' && *At <= '9') Digits.AppendChar(TCHAR(*At));
		if (*At == 'e') { Exponent = std::atoi(At + 1); break; }
	}
	const int32 Point = Exponent + 1;  // digits before the point
	FDecimal Out;
	if (Point <= 0) { Out.Frac = Repeat(TEXT('0'), -Point) + Digits; }
	else if (Point >= Digits.Len()) { Out.Int = Digits + Repeat(TEXT('0'), Point - Digits.Len()); }
	else { Out.Int = Digits.Left(Point); Out.Frac = Digits.Mid(Point); }
	while (Out.Int.Len() > 1 && Out.Int[0] == TEXT('0')) Out.Int.RightChopInline(1);
	while (Out.Frac.EndsWith(TEXT("0"))) Out.Frac.LeftChopInline(1);
	return Out;
}

// Add Delta (+1 or -1) to a decimal digit string without leading zeros (never below 0).
FString Step(const FString& Digits, int32 Delta)
{
	FString Out = Digits;
	for (int32 At = Out.Len() - 1; At >= 0; --At)
	{
		const int32 Digit = Out[At] - TEXT('0') + Delta;
		if (Digit >= 0 && Digit <= 9) { Out[At] = TCHAR(TEXT('0') + Digit); break; }
		Out[At] = Delta > 0 ? TEXT('0') : TEXT('9');
		if (At == 0 && Delta > 0) Out = TEXT("1") + Out;
	}
	while (Out.Len() > 1 && Out[0] == TEXT('0')) Out.RightChopInline(1);
	return Out;
}

// Fixed-width digit strings in [Lo, Hi] (Lo, Hi of one length, leading zeros allowed).
FString SameLength(const FString& Lo, const FString& Hi)
{
	if (Lo == Hi) return Lit(Lo);
	const int32 Rest = Lo.Len() - 1;
	const TCHAR A = Lo[0], B = Hi[0];
	const FString RestLo = Lo.Mid(1), RestHi = Hi.Mid(1);
	if (A == B) return Seq({Lit(A), SameLength(RestLo, RestHi)});
	const bool bLoZeros = RestLo == Repeat(TEXT('0'), Rest);
	const bool bHiNines = RestHi == Repeat(TEXT('9'), Rest);
	TArray<FString> Alternatives;
	const TCHAR First = bLoZeros ? A : TCHAR(A + 1);
	const TCHAR Last = bHiNines ? B : TCHAR(B - 1);
	if (!bLoZeros) Alternatives.Add(Seq({Lit(A), SameLength(RestLo, Repeat(TEXT('9'), Rest))}));
	if (First <= Last) Alternatives.Add(Seq({Class(First, Last), AnyDigits(Rest)}));
	if (!bHiNines) Alternatives.Add(Seq({Lit(B), SameLength(Repeat(TEXT('0'), Rest), RestHi)}));
	return Alt(Alternatives);
}

// JSON integer texts in [Lo, Hi]; an empty Hi is unbounded (up to MaxDigits digits).
FString IntegerRange(const FString& Lo, const FString& Hi)
{
	TArray<FString> Alternatives;
	if (Hi.IsEmpty())
	{
		Alternatives.Add(SameLength(Lo, Repeat(TEXT('9'), Lo.Len())));
		if (Lo.Len() < MaxDigits) Alternatives.Add(FString::Printf(TEXT("[1-9] [0-9]{%d,%d}"), Lo.Len(), MaxDigits - 1));
		return Alt(Alternatives);
	}
	for (int32 Length = Lo.Len(); Length <= Hi.Len(); ++Length)
	{
		Alternatives.Add(SameLength(Length == Lo.Len() ? Lo : TEXT("1") + Repeat(TEXT('0'), Length - 1),
			Length == Hi.Len() ? Hi : Repeat(TEXT('9'), Length)));
	}
	return Alt(Alternatives);
}

// Non-empty fraction digits S with 0.S >= 0.D (D non-empty, no trailing zero).
FString FractionAtLeast(const FString& D)
{
	TArray<FString> Alternatives;
	if (D[0] < TEXT('9')) Alternatives.Add(Seq({Class(TCHAR(D[0] + 1), TEXT('9')), TEXT("[0-9]*")}));
	Alternatives.Add(Seq({Lit(D[0]), D.Len() == 1 ? FString(TEXT("[0-9]*")) : FractionAtLeast(D.Mid(1))}));
	return Alt(Alternatives);
}

// Non-empty fraction digits S with 0.S <= 0.D (D non-empty, no trailing zero).
FString FractionAtMost(const FString& D)
{
	TArray<FString> Alternatives;
	if (D[0] > TEXT('0')) Alternatives.Add(Seq({Class(TEXT('0'), TCHAR(D[0] - 1)), TEXT("[0-9]*")}));
	Alternatives.Add(Seq({Lit(D[0]), D.Len() == 1 ? FString(TEXT("\"0\"*")) : TEXT("(") + FractionAtMost(D.Mid(1)) + TEXT(")?")}));
	return Alt(Alternatives);
}

// Non-empty fraction digits S with 0.A <= 0.S <= 0.B (A may be empty, B not; no trailing zeros; A < B).
FString FractionBetween(const FString& A, const FString& B)
{
	const int32 Width = FMath::Max(A.Len(), B.Len());
	const FString PadA = A + Repeat(TEXT('0'), Width - A.Len()), PadB = B + Repeat(TEXT('0'), Width - B.Len());
	int32 At = 0;
	while (PadA[At] == PadB[At]) ++At;
	FString RestA = PadA.Mid(At + 1), RestB = PadB.Mid(At + 1);
	while (RestA.EndsWith(TEXT("0"))) RestA.LeftChopInline(1);
	while (RestB.EndsWith(TEXT("0"))) RestB.LeftChopInline(1);
	const TCHAR X = PadA[At], Y = PadB[At];
	TArray<FString> Alternatives;
	Alternatives.Add(Seq({Lit(X), RestA.IsEmpty() ? FString(TEXT("[0-9]*")) : FractionAtLeast(RestA)}));
	if (Y - X > 1) Alternatives.Add(Seq({Class(TCHAR(X + 1), TCHAR(Y - 1)), TEXT("[0-9]*")}));
	Alternatives.Add(Seq({Lit(Y), RestB.IsEmpty() ? FString(TEXT("\"0\"*")) : TEXT("(") + FractionAtMost(RestB) + TEXT(")?")}));
	const FString Branched = Seq({Lit(PadA.Left(At)), Alt(Alternatives)});
	// A itself, or A with trailing zeros, ends before the branch point.
	if (A.Len() <= At) return Alt({Branched, A.IsEmpty() ? FString(TEXT("\"0\"+")) : Seq({Lit(A), TEXT("\"0\"*")})});
	return Branched;
}

const TCHAR* const AnyFraction = TEXT("(\".\" [0-9]+)?");
const TCHAR* const ZeroFraction = TEXT("(\".\" \"0\"+)?");

// Number texts in [Lo, Hi] for Lo >= 0; a null Hi is unbounded.
FString NonNegative(const FDecimal& Lo, const FDecimal* Hi, bool bInteger)
{
	if (bInteger) return IntegerRange(Lo.Int, Hi ? Hi->Int : FString());
	if (Hi && Hi->Int == Lo.Int)
	{
		if (Hi->Frac == Lo.Frac) return Lo.Frac.IsEmpty() ? Seq({Lit(Lo.Int), ZeroFraction}) : Seq({Lit(Lo.Int), TEXT("\".\""), Lit(Lo.Frac), TEXT("\"0\"*")});
		const FString Fraction = FractionBetween(Lo.Frac, Hi->Frac);
		return Lo.Frac.IsEmpty() ? Seq({Lit(Lo.Int), TEXT("(\".\" ") + Fraction + TEXT(")?")}) : Seq({Lit(Lo.Int), TEXT("\".\""), Fraction});
	}
	TArray<FString> Alternatives;
	Alternatives.Add(Lo.Frac.IsEmpty() ? Seq({Lit(Lo.Int), AnyFraction}) : Seq({Lit(Lo.Int), TEXT("\".\""), FractionAtLeast(Lo.Frac)}));
	const FString Above = Step(Lo.Int, 1);
	if (!Hi)
	{
		Alternatives.Add(Seq({IntegerRange(Above, FString()), AnyFraction}));
		return Alt(Alternatives);
	}
	if (Above != Hi->Int) Alternatives.Add(Seq({IntegerRange(Above, Step(Hi->Int, -1)), AnyFraction}));
	Alternatives.Add(Hi->Frac.IsEmpty() ? Seq({Lit(Hi->Int), ZeroFraction})
		: Seq({Lit(Hi->Int), TEXT("(\".\" ") + FractionAtMost(Hi->Frac) + TEXT(")?")}));
	return Alt(Alternatives);
}

bool ReadBound(const TSharedPtr<FJsonObject>& Schema, const TCHAR* Field, double& Out)
{
	return Schema->TryGetNumberField(Field, Out) && std::isfinite(Out);
}
} // namespace

FString NumberRange(const TSharedPtr<FJsonObject>& Schema, bool bInteger)
{
	double Min = 0.0, Max = 0.0, Exclusive = 0.0;
	bool bMin = ReadBound(Schema, TEXT("minimum"), Min);
	bool bMax = ReadBound(Schema, TEXT("maximum"), Max);
	if (bInteger)
	{
		if (bMin) Min = std::ceil(Min);
		if (bMax) Max = std::floor(Max);
		if (ReadBound(Schema, TEXT("exclusiveMinimum"), Exclusive)) { Min = bMin ? FMath::Max(Min, std::floor(Exclusive) + 1.0) : std::floor(Exclusive) + 1.0; bMin = true; }
		if (ReadBound(Schema, TEXT("exclusiveMaximum"), Exclusive)) { Max = bMax ? FMath::Min(Max, std::ceil(Exclusive) - 1.0) : std::ceil(Exclusive) - 1.0; bMax = true; }
	}
	if ((!bMin && !bMax) || (bMin && bMax && Min > Max)) return FString();
	if (bMin && Min == 0.0 && !bMax) return bInteger ? TEXT("uint") : TEXT("unumber");
	const FDecimal Zero;
	if (bMin && Min >= 0.0)
	{
		const FDecimal Hi = ToDecimal(Max);
		return NonNegative(ToDecimal(Min), bMax ? &Hi : nullptr, bInteger);
	}
	const FDecimal NegLo = ToDecimal(-Min);  // the magnitude bound of the negative side
	if (bMax && Max < 0.0) return Seq({TEXT("\"-\""), NonNegative(ToDecimal(-Max), bMin ? &NegLo : nullptr, bInteger)});
	const FString Negative = Seq({TEXT("\"-\""), NonNegative(Zero, bMin ? &NegLo : nullptr, bInteger)});
	const FDecimal Hi = ToDecimal(Max);
	return Alt({Negative, NonNegative(Zero, bMax ? &Hi : nullptr, bInteger)});
}
} // namespace Detail
} // namespace McpGatewayGrammar
