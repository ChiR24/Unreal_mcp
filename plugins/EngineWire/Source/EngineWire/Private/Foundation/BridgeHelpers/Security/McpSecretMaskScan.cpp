#include "Foundation/BridgeHelpers/Security/McpSecretMaskScan.h"

namespace McpSecretMaskScan
{
int32 BackslashRunAt(const FString& Text, int32 Index)
{
	int32 Run = 0;
	while (Index + Run < Text.Len() && Text[Index + Run] == '\\')
	{
		++Run;
	}
	return Run;
}

// Whether a quote starts at Index (its backslashes included).
bool ReadQuoteAt(const FString& Text, int32 Index, FMcpQuote& Quote, bool bEscapes)
{
	const int32 Run = bEscapes ? BackslashRunAt(Text, Index) : 0;
	if (Index + Run >= Text.Len() || (Text[Index + Run] != '"' && Text[Index + Run] != '\''))
	{
		return false;
	}
	Quote.Length = Run + 1;
	Quote.Depth = Run % 2 == 1 ? Run : 0;
	Quote.Char = Text[Index + Run];
	return true;
}

// Whether the backslashes at Index escape Letter (\n, \r, \t in JSON text).
bool IsEscapeOf(const FString& Text, int32 Index, TCHAR Letter)
{
	const int32 Run = BackslashRunAt(Text, Index);
	return Run % 2 == 1 && Index + Run < Text.Len() && Text[Index + Run] == Letter;
}

// A line ends at CR or LF, or at their escapes in JSON text.
bool IsLineEndAt(const FString& Text, int32 Index, bool bEscapes)
{
	return Text[Index] == '\r' || Text[Index] == '\n'
		|| (bEscapes && (IsEscapeOf(Text, Index, 'n') || IsEscapeOf(Text, Index, 'r')));
}

bool ReadsEscapes(const FMcpQuote* String)
{
	return String && (String->Char == '"' || String->Depth > 0);
}

// How far one step goes from Index: one character, or a run of backslashes with the character an odd run escapes.
int32 StepAt(const FString& Text, int32 Index, bool bEscapes = true)
{
	if (!bEscapes || Text[Index] != '\\')
	{
		return 1;
	}
	const int32 Run = BackslashRunAt(Text, Index);
	return Run + (Run % 2 == 1 && Index + Run < Text.Len() ? 1 : 0);
}

// Skip a single optional surrounding quote so JSON-like `"token":"x"` is masked, and `\"token\":\"x\"` inside a JSON
// string as well. Returns whether one was skipped, and which.
bool SkipOptionalQuote(const FString& Text, int32& Cursor, FMcpQuote& Quote)
{
	if (!ReadQuoteAt(Text, Cursor, Quote))
	{
		return false;
	}
	Cursor += Quote.Length;
	return true;
}

// The end of a plain value: it stops at whitespace and at a quote, and where escapes are read at an escaped quote
// (with its backslashes), line end or tab.
int32 PlainValueEnd(const FString& Text, int32 Cursor, bool bEscapes)
{
	FMcpQuote Quote;
	while (Cursor < Text.Len() && !FChar::IsWhitespace(Text[Cursor]) && !ReadQuoteAt(Text, Cursor, Quote, bEscapes)
		&& !IsLineEndAt(Text, Cursor, bEscapes) && !(bEscapes && IsEscapeOf(Text, Cursor, 't')))
	{
		Cursor += StepAt(Text, Cursor, bEscapes);
	}
	return Cursor;
}

// The end of an Authorization header's credential (RFC 9110: a token68, or auth-params `name=value` or
// `name="value"` joined by commas and blanks). In a string (Enclosing: the quote that opened it), it ends at the next
// quote of that form, and quotes of other forms (Digest's, escaped once more) are part of it. Otherwise it runs to the
// end of the line, taking each quoted value that follows `=` and closes on the same line whole; any other quote ends
// it. Blanks before the end are not part of it.
int32 HeaderCredentialEnd(const FString& Text, int32 Start, const FMcpQuote* Enclosing, bool bEscapes)
{
	int32 Cursor = Start;
	while (Cursor < Text.Len() && !IsLineEndAt(Text, Cursor, bEscapes))
	{
		FMcpQuote Quote;
		if (!ReadQuoteAt(Text, Cursor, Quote, bEscapes))
		{
			Cursor += StepAt(Text, Cursor, bEscapes);
			continue;
		}
		if (Enclosing)
		{
			if (Quote.IsSameAs(*Enclosing))
			{
				break;
			}
			Cursor += Quote.Length;
			continue;
		}
		// RFC 9110 allows blanks on either side of an auth-param's `=` (`response = "6629"`).
		int32 Before = Cursor;
		while (Before > Start && (Text[Before - 1] == ' ' || Text[Before - 1] == '\t'))
		{
			--Before;
		}
		if (Before > Start && Text[Before - 1] == '=')
		{
			int32 Close = Cursor + Quote.Length;
			bool bClosed = false;
			while (Close < Text.Len() && !IsLineEndAt(Text, Close, bEscapes))
			{
				FMcpQuote Next;
				if (ReadQuoteAt(Text, Close, Next, bEscapes))
				{
					Close += Next.Length;
					if (Next.IsSameAs(Quote))
					{
						bClosed = true;
						break;
					}
					continue;
				}
				Close += StepAt(Text, Close, bEscapes);
			}
			if (bClosed)
			{
				Cursor = Close;
				continue;
			}
		}
		break;
	}
	while (Cursor > Start && (Text[Cursor - 1] == ' ' || Text[Cursor - 1] == '\t'))
	{
		--Cursor;
	}
	return Cursor;
}

void FMcpLineQuotes::AdvanceTo(const FString& Text, int32 Target)
{
	while (Scanned < Target && Scanned < Text.Len())
	{
		if (Text[Scanned] == '\r' || Text[Scanned] == '\n')
		{
			Counts.Reset();
			bHasLast = false;
			++Scanned;
			continue;
		}
		FMcpQuote Quote;
		if (ReadQuoteAt(Text, Scanned, Quote))
		{
			++Counts.FindOrAdd(KeyOf(Quote));
			Last = Quote;
			bHasLast = true;
			Scanned += Quote.Length;
			continue;
		}
		Scanned += StepAt(Text, Scanned);
	}
}

const FMcpQuote* FMcpLineQuotes::Enclosing() const
{
	const int32* Count = bHasLast ? Counts.Find(KeyOf(Last)) : nullptr;
	return Count && *Count % 2 == 1 ? &Last : nullptr;
}
}  // namespace McpSecretMaskScan
