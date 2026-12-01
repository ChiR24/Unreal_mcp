// Copyright (c) 2025 EngineWire Contributors
//
// Perforce's text, read purely: -ztag records, typemap lines, wildcard paths, and whether a file type is exclusive.

#include "Locks/McpLocks.h"

namespace McpLocks
{
TArray<TMap<FString, FString>> ParseZtag(const FString& Output)
{
	TArray<TMap<FString, FString>> Out;
	TArray<FString> Lines;
	Output.ParseIntoArrayLines(Lines, false);
	bool bOpen = false;
	for (FString Line : Lines)
	{
		Line.TrimEndInline();
		if (Line.IsEmpty())
		{
			bOpen = false;
			continue;
		}
		if (!Line.StartsWith(TEXT("... ")))
		{
			continue;
		}
		while (Line.RemoveFromStart(TEXT("... ")))
		{
		}
		FString Field, Value;
		if (!Line.Split(TEXT(" "), &Field, &Value))
		{
			Field = Line;
		}
		if (!bOpen)
		{
			Out.AddDefaulted();
			bOpen = true;
		}
		Out.Last().Add(Field, Value);
	}
	return Out;
}

TArray<FTypeMapLine> ParseTypeMap(const FString& ZtagOutput)
{
	TArray<FTypeMapLine> Out;
	for (const TMap<FString, FString>& Record : ParseZtag(ZtagOutput))
	{
		for (int32 Index = 0; const FString* Entry = Record.Find(FString::Printf(TEXT("TypeMap%d"), Index)); ++Index)
		{
			FTypeMapLine Line;
			FString Path;
			if (!Entry->TrimStartAndEnd().Split(TEXT(" "), &Line.Type, &Path))
			{
				continue;
			}
			Path = Path.TrimStartAndEnd().TrimQuotes();
			Line.bExclude = Path.RemoveFromStart(TEXT("-"));
			Line.Path = Path;
			Out.Add(Line);
		}
	}
	return Out;
}

bool PerforceMatch(const FString& Pattern, const FString& DepotPath, bool bCaseSensitive)
{
	// Tokens: 0 a literal character, 1 '*' (or %%n: within one directory), 2 '...' (anything).
	TArray<TPair<int32, TCHAR>> Tokens;
	for (int32 Index = 0; Index < Pattern.Len();)
	{
		if (Pattern.Mid(Index, 3) == TEXT("..."))
		{
			Tokens.Add({2, 0});
			Index += 3;
		}
		else if (Pattern[Index] == TEXT('*'))
		{
			Tokens.Add({1, 0});
			++Index;
		}
		else if (Pattern.Mid(Index, 2) == TEXT("%%") && Index + 2 < Pattern.Len() && FChar::IsDigit(Pattern[Index + 2]))
		{
			Tokens.Add({1, 0});
			Index += 3;
		}
		else
		{
			Tokens.Add({0, Pattern[Index++]});
		}
	}
	// Match[j]: the tokens so far match DepotPath's first j characters.
	const int32 Length = DepotPath.Len();
	TArray<bool> Match;
	Match.Init(false, Length + 1);
	Match[0] = true;
	for (const TPair<int32, TCHAR>& Token : Tokens)
	{
		TArray<bool> Next;
		Next.Init(false, Length + 1);
		for (int32 J = 0; J <= Length; ++J)
		{
			if (Token.Key == 0)
			{
				const bool bSame = J > 0 && (bCaseSensitive ? DepotPath[J - 1] == Token.Value : FChar::ToLower(DepotPath[J - 1]) == FChar::ToLower(Token.Value));
				Next[J] = bSame && Match[J - 1];
			}
			else
			{
				// A wildcard extends a match: '...' over any character, '*' over any but '/'.
				Next[J] = Match[J] || (J > 0 && Next[J - 1] && (Token.Key == 2 || DepotPath[J - 1] != TEXT('/')));
			}
		}
		Match = MoveTemp(Next);
	}
	return Match[Length];
}

FString TypeMapType(const TArray<FTypeMapLine>& Lines, const FString& DepotPath, bool bCaseSensitive)
{
	FString Type;
	for (const FTypeMapLine& Line : Lines)
	{
		if (PerforceMatch(Line.Path, DepotPath, bCaseSensitive))
		{
			Type = Line.bExclude ? FString() : Line.Type;
		}
	}
	return Type;
}

bool IsExclusiveType(const FString& Type)
{
	FString Base, Modifiers;
	return Type.Split(TEXT("+"), &Base, &Modifiers) && Modifiers.Contains(TEXT("l"), ESearchCase::CaseSensitive);
}
} // namespace McpLocks
