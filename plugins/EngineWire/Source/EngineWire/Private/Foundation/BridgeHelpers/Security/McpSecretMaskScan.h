// McpSecretMaskScan.h — how the secret masker reads text: quotes bare or escaped (JSON text that holds a script or
// JSON as a string), line ends, and where an Authorization header's credential ends. Used by McpSecretMaskText.cpp.

#pragma once

#include "CoreMinimal.h"

namespace McpSecretMaskScan
{
// A quote, bare or escaped. In JSON text that holds a script or JSON as a string, a quote of the inner text is
// written with backslashes before it: an odd run of them escapes it (Depth is their count, 1 for \", 3 for \\\"); an
// even run is that many literal backslashes and the quote after them is a bare one (Depth 0).
struct FMcpQuote
{
	int32 Length = 0;
	int32 Depth = 0;
	TCHAR Char = 0;

	bool IsSameAs(const FMcpQuote& Other) const
	{
		return Depth == Other.Depth && Char == Other.Char;
	}
};

// Whether a quote starts at Index (its backslashes included). Without escapes only a bare quote is one.
bool ReadQuoteAt(const FString& Text, int32 Index, FMcpQuote& Quote, bool bEscapes = true);

// A line ends at CR or LF, or, where escapes are read, at their escapes.
bool IsLineEndAt(const FString& Text, int32 Index, bool bEscapes = true);

// Whether backslash escapes are read in a value: inside a double-quoted string (JSON, a .t3d's names and strings, C
// and Python string literals), and inside any string escaped once more, \n, \r, \t and \" are one character each.
// Anywhere else a backslash is a character like any other, as in a password in an .ini file or a log line.
bool ReadsEscapes(const FMcpQuote* String);

// Skip a single optional surrounding quote so JSON-like `"token":"x"` is masked, and `\"token\":\"x\"` inside a JSON
// string as well. Returns whether one was skipped, and which.
bool SkipOptionalQuote(const FString& Text, int32& Cursor, FMcpQuote& Quote);

// The end of a plain value: it stops at whitespace and at a quote, and where escapes are read at an escaped quote
// (with its backslashes), line end or tab.
int32 PlainValueEnd(const FString& Text, int32 Cursor, bool bEscapes);

// The end of a value that opened with a quote (`password="a b"`, `"password": "a\"b"`): the next quote of that form,
// blanks and quotes of other forms included. A backslash escapes the character after it, as in the strings these
// values are written in, so an escaped quote is part of the value. It stops at the end of its line, and inside a
// string escaped once more (Opening.Depth > 0) at an escaped line end of the text around it.
int32 QuotedValueEnd(const FString& Text, int32 Cursor, const FMcpQuote& Opening);

// The end of an Authorization header's credential (RFC 9110: a token68, or auth-params `name=value` or
// `name="value"` joined by commas and blanks). In a string (Enclosing: the quote that opened it), it ends at the next
// quote of that form, and quotes of other forms (Digest's, escaped once more) are part of it. Otherwise it runs to the
// end of the line, taking each quoted value that follows `=` (blanks between them allowed) and closes on the same
// line whole; any other quote ends it. Blanks before the end are not part of it. Line ends are read as bEscapes
// says; a quote is always read with its backslashes (RFC 9110's quoted-pair: `\"` inside a quoted value is part of it).
int32 HeaderCredentialEnd(const FString& Text, int32 Start, const FMcpQuote* Enclosing, bool bEscapes);

// Which string, if any, a position on a line sits in: the innermost one still open there. A quote closes the string
// of its form that is open (and any opened inside it), or opens one, outside any string or escaped deeper than the
// open one: so after `"print(\"x\"); ` the outer string is still the one around what follows. Inside a string a quote
// of another form at its depth is a character of it, and a single quote right after a letter or digit is an
// apostrophe. It reads forward only, as the masker finds values in order, so a pass reads each character once.
struct FMcpLineQuotes
{
	int32 Scanned = 0;
	TArray<FMcpQuote> Open;

	void AdvanceTo(const FString& Text, int32 Target);

	const FMcpQuote* Enclosing() const
	{
		return Open.Num() > 0 ? &Open.Last() : nullptr;
	}
};
}  // namespace McpSecretMaskScan
