// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The tokens of a program (McpDatalog.h): names, variables, numbers, strings, punctuation; % comments skipped.

#include "CoreMinimal.h"

namespace McpDatalog
{
struct FLexer
{
	const FString& Text;
	int32 At = 0;
	int32 Line = 1;

	void Skip()
	{
		while (At < Text.Len())
		{
			const TCHAR C = Text[At];
			if (C == TEXT('\n'))
			{
				++Line;
				++At;
			}
			else if (FChar::IsWhitespace(C))
			{
				++At;
			}
			else if (C == TEXT('%'))
			{
				while (At < Text.Len() && Text[At] != TEXT('\n'))
				{
					++At;
				}
			}
			else
			{
				break;
			}
		}
	}
	bool Eat(const TCHAR* Token)
	{
		Skip();
		const int32 Len = FCString::Strlen(Token);
		if (Text.Mid(At, Len) == Token)
		{
			At += Len;
			return true;
		}
		return false;
	}
	TCHAR Peek()
	{
		Skip();
		return At < Text.Len() ? Text[At] : TEXT('\0');
	}
	/** A name, a variable, a number or a string (unquoted, escapes read); empty at none. */
	bool Word(FString& Out, bool& bQuoted)
	{
		Skip();
		Out.Reset();
		bQuoted = false;
		if (At < Text.Len() && Text[At] == TEXT('"'))
		{
			bQuoted = true;
			for (++At; At < Text.Len() && Text[At] != TEXT('"'); ++At)
			{
				if (Text[At] == TEXT('\\') && At + 1 < Text.Len())
				{
					++At;
					Out += Text[At] == TEXT('n') ? TEXT('\n') : Text[At];
					continue;
				}
				Out += Text[At];
			}
			if (At >= Text.Len())
			{
				return false;
			}
			++At;
			return true;
		}
		while (At < Text.Len() && (FChar::IsAlnum(Text[At]) || Text[At] == TEXT('_') || Text[At] == TEXT('\'')))
		{
			Out += Text[At++];
		}
		if (Out.IsEmpty() && At < Text.Len() && Text[At] == TEXT('-') && At + 1 < Text.Len() && FChar::IsDigit(Text[At + 1]))
		{
			Out += Text[At++];
			while (At < Text.Len() && FChar::IsDigit(Text[At]))
			{
				Out += Text[At++];
			}
		}
		return !Out.IsEmpty();
	}
};

inline bool IsVariable(const FString& Word, bool bQuoted)
{
	return !bQuoted && (FChar::IsUpper(Word[0]) || Word[0] == TEXT('_'));
}
} // namespace McpDatalog
