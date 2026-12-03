// Copyright (c) 2025 EngineWire Contributors
//
// The Soufflé lexer (McpSouffleLexer.h): directives, identifiers, strings, numbers in decimal and hex, floats,
// punctuation, and // and /* */ comments.

#include "Foundation/Datalog/Souffle/McpSouffleLexer.h"

namespace McpDatalog::Souffle
{
namespace
{
bool IsIdentStart(TCHAR C) { return FChar::IsAlpha(C) || C == TEXT('_') || C == TEXT('?'); }
bool IsIdentChar(TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('?'); }
} // namespace

bool Lex(const FString& Src, TArray<FTok>& Out, FString& Error)
{
	static const TSet<FString> Directives = {TEXT("decl"), TEXT("input"), TEXT("output"), TEXT("functor"), TEXT("type"), TEXT("printsize")};
	int32 Line = 1;
	const int32 N = Src.Len();
	for (int32 I = 0; I < N;)
	{
		const TCHAR C = Src[I];
		if (C == TEXT('\n'))
		{
			++Line;
			++I;
			continue;
		}
		if (FChar::IsWhitespace(C))
		{
			++I;
			continue;
		}
		if (C == TEXT('/') && I + 1 < N && Src[I + 1] == TEXT('/'))
		{
			while (I < N && Src[I] != TEXT('\n')) ++I;
			continue;
		}
		if (C == TEXT('/') && I + 1 < N && Src[I + 1] == TEXT('*'))
		{
			I += 2;
			while (I + 1 < N && !(Src[I] == TEXT('*') && Src[I + 1] == TEXT('/')))
			{
				Line += Src[I] == TEXT('\n') ? 1 : 0;
				++I;
			}
			if (I + 1 >= N)
			{
				Error = FString::Printf(TEXT("line %d: a /* comment is never closed"), Line);
				return false;
			}
			I += 2;
			continue;
		}
		FTok Tok;
		Tok.Line = Line;
		if (C == TEXT('.') && I + 1 < N && FChar::IsAlpha(Src[I + 1]))
		{
			int32 J = I + 1;
			while (J < N && IsIdentChar(Src[J])) ++J;
			const FString Word = Src.Mid(I + 1, J - I - 1);
			if (Directives.Contains(Word))
			{
				Tok.Kind = ETok::Directive;
				Tok.Text = Word;
				Out.Add(Tok);
				I = J;
				continue;
			}
		}
		if (IsIdentStart(C))
		{
			int32 J = I;
			while (J < N && IsIdentChar(Src[J])) ++J;
			Tok.Kind = ETok::Ident;
			Tok.Text = Src.Mid(I, J - I);
			Out.Add(Tok);
			I = J;
			continue;
		}
		if (FChar::IsDigit(C))
		{
			int32 J = I;
			if (C == TEXT('0') && I + 1 < N && (Src[I + 1] == TEXT('x') || Src[I + 1] == TEXT('X')))
			{
				J = I + 2;
				while (J < N && FChar::IsHexDigit(Src[J])) ++J;
				Tok.Kind = ETok::Int;
				Tok.Int = FCString::Strtoui64(*Src.Mid(I + 2, J - I - 2), nullptr, 16);
				Out.Add(Tok);
				I = J;
				continue;
			}
			while (J < N && FChar::IsDigit(Src[J])) ++J;
			bool bReal = false;
			if (J + 1 < N && Src[J] == TEXT('.') && FChar::IsDigit(Src[J + 1]))
			{
				bReal = true;
				++J;
				while (J < N && FChar::IsDigit(Src[J])) ++J;
			}
			if (J < N && (Src[J] == TEXT('e') || Src[J] == TEXT('E')))
			{
				int32 K = J + 1;
				if (K < N && (Src[K] == TEXT('+') || Src[K] == TEXT('-'))) ++K;
				if (K < N && FChar::IsDigit(Src[K]))
				{
					bReal = true;
					J = K;
					while (J < N && FChar::IsDigit(Src[J])) ++J;
				}
			}
			const FString Text = Src.Mid(I, J - I);
			Tok.Kind = bReal ? ETok::Real : ETok::Int;
			Tok.Real = FCString::Atod(*Text);
			Tok.Int = bReal ? 0 : FCString::Atoi64(*Text);
			Out.Add(Tok);
			I = J;
			continue;
		}
		if (C == TEXT('"'))
		{
			FString Text;
			int32 J = I + 1;
			for (; J < N && Src[J] != TEXT('"'); ++J)
			{
				if (Src[J] == TEXT('\n'))
				{
					Error = FString::Printf(TEXT("line %d: a string runs past the end of its line"), Line);
					return false;
				}
				if (Src[J] == TEXT('\\') && J + 1 < N)
				{
					const TCHAR E = Src[++J];
					Text.AppendChar(E == TEXT('n') ? TEXT('\n') : E == TEXT('t') ? TEXT('\t') : E);
					continue;
				}
				Text.AppendChar(Src[J]);
			}
			if (J >= N)
			{
				Error = FString::Printf(TEXT("line %d: a string is never closed"), Line);
				return false;
			}
			Tok.Kind = ETok::String;
			Tok.Text = MoveTemp(Text);
			Out.Add(Tok);
			I = J + 1;
			continue;
		}
		static const TCHAR* const Two[] = {TEXT(":-"), TEXT("!="), TEXT("<="), TEXT(">="), TEXT("<:")};
		bool bTwo = false;
		for (const TCHAR* P : Two)
		{
			if (I + 1 < N && Src[I] == P[0] && Src[I + 1] == P[1])
			{
				Tok.Kind = ETok::Punct;
				Tok.Text = P;
				Out.Add(Tok);
				I += 2;
				bTwo = true;
				break;
			}
		}
		if (bTwo)
		{
			continue;
		}
		if (FCString::Strchr(TEXT("(),.:!=<>+-*/%^{};@"), C))
		{
			Tok.Kind = ETok::Punct;
			Tok.Text = FString(1, &C);
			Out.Add(Tok);
			++I;
			continue;
		}
		Error = FString::Printf(TEXT("line %d: no token starts with '%c'"), Line, C);
		return false;
	}
	FTok End;
	End.Line = Line;
	Out.Add(End);
	return true;
}

const TSet<FString>& TermFunctors()
{
	static const TSet<FString> Names = {TEXT("cat"), TEXT("strlen"), TEXT("substr"), TEXT("to_number"), TEXT("to_string"), TEXT("to_float"),
										TEXT("to_unsigned"), TEXT("ord"), TEXT("min"), TEXT("max"), TEXT("lower"), TEXT("upper"), TEXT("as")};
	return Names;
}
} // namespace McpDatalog::Souffle
