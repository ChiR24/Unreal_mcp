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

// The end of a value that opened with a quote: the next quote of that form; an escaped quote, a blank and a quote of
// another form are part of it. It stops at the end of its line, and inside a string escaped once more at an escaped
// line end of the text around it (a run of backslashes no longer than the opening quote's).
int32 QuotedValueEnd(const FString& Text, int32 Cursor, const FMcpQuote& Opening)
{
	while (Cursor < Text.Len() && Text[Cursor] != '\r' && Text[Cursor] != '\n')
	{
		const int32 Run = BackslashRunAt(Text, Cursor);
		if (Run > 0 && Run <= Opening.Depth && (IsEscapeOf(Text, Cursor, 'n') || IsEscapeOf(Text, Cursor, 'r')))
		{
			break;
		}
		FMcpQuote Quote;
		if (ReadQuoteAt(Text, Cursor, Quote) && Quote.IsSameAs(Opening))
		{
			return Cursor + Quote.Length - 1 - Opening.Depth;  // escaped backslashes before it (`"ab\\"`) are the value's
		}
		Cursor += StepAt(Text, Cursor);
	}
	return Cursor;
}

// The end of an Authorization header's credential (RFC 9110: a token68, or auth-params `name=value` or
// `name="value"` joined by commas and blanks). In a string (Enclosing: the quote that opened it), it ends at the next
// quote of that form, and quotes of other forms (Digest's, escaped once more) are part of it. Otherwise it runs to the
// end of the line, taking each quoted value that follows `=` and closes on the same line whole; any other quote ends
// it. Blanks before the end are not part of it. A quote is read with its backslashes whether or not the text around
// it reads escapes: inside a quoted value `\"` is a quoted-pair (RFC 9110), part of the value, and a log line can
// hold a header whose quotes were escaped when it was written.
int32 HeaderCredentialEnd(const FString& Text, int32 Start, const FMcpQuote* Enclosing, bool bEscapes)
{
	int32 Cursor = Start;
	while (Cursor < Text.Len() && !IsLineEndAt(Text, Cursor, bEscapes))
	{
		FMcpQuote Quote;
		if (!ReadQuoteAt(Text, Cursor, Quote))
		{
			Cursor += StepAt(Text, Cursor, bEscapes);
			continue;
		}
		if (Enclosing)
		{
			if (Quote.IsSameAs(*Enclosing))
			{
				Cursor += Quote.Length - 1 - Enclosing->Depth;  // escaped backslashes before it are the credential's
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
				if (ReadQuoteAt(Text, Close, Next))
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
			Open.Reset();
			++Scanned;
			continue;
		}
		FMcpQuote Quote;
		if (ReadQuoteAt(Text, Scanned, Quote))
		{
			int32 Same = Open.Num() - 1;
			while (Same >= 0 && !Open[Same].IsSameAs(Quote))
			{
				--Same;
			}
			// A quote of another form at the open string's own depth is a character of it (`"it's"`, `'say "hi"'`), and
			// so is a single quote right after a letter or digit (`Don't`, `StaticMesh'/Game/X'`); a deeper one opens a
			// string inside it.
			const bool bApostrophe = Quote.Char == '\'' && Scanned > 0 && FChar::IsAlnum(Text[Scanned - 1]);
			if (Same >= 0)
			{
				Open.SetNum(Same);
			}
			else if (!bApostrophe && (Open.Num() == 0 || Quote.Depth > Open.Last().Depth))
			{
				Open.Add(Quote);
			}
			Scanned += Quote.Length;
			continue;
		}
		Scanned += StepAt(Text, Scanned);
	}
}
}  // namespace McpSecretMaskScan
