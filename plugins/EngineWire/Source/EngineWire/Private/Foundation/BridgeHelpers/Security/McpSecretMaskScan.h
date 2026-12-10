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

// Whether a quote starts at Index (its backslashes included).
bool ReadQuoteAt(const FString& Text, int32 Index, FMcpQuote& Quote);

// A line ends at CR or LF, or at their escapes in JSON text.
bool IsLineEndAt(const FString& Text, int32 Index);

// Skip a single optional surrounding quote so JSON-like `"token":"x"` is masked, and `\"token\":\"x\"` inside a JSON
// string as well. Returns whether one was skipped, and which.
bool SkipOptionalQuote(const FString& Text, int32& Cursor, FMcpQuote& Quote);

// The end of a plain value: it stops at whitespace, at a quote (escaped ones with their backslashes), and at an
// escaped line end or tab.
int32 PlainValueEnd(const FString& Text, int32 Cursor);

// The end of an Authorization header's credential (RFC 9110: a token68, or auth-params `name=value` or
// `name="value"` joined by commas and blanks). In a string (Enclosing: the quote that opened it), it ends at the next
// quote of that form, and quotes of other forms (Digest's, escaped once more) are part of it. Otherwise it runs to the
// end of the line, taking each quoted value that follows `=` and closes on the same line whole; any other quote ends
// it. Blanks before the end are not part of it.
int32 HeaderCredentialEnd(const FString& Text, int32 Start, const FMcpQuote* Enclosing);

// Which string, if any, a position on a line sits in: the last quote before it on that line, when the line holds an
// odd count of quotes of its form up to there. It reads forward only, as the masker finds headers in order, so a
// pass over the text reads each character once.
struct FMcpLineQuotes
{
	int32 Scanned = 0;
	TMap<uint32, int32> Counts;
	FMcpQuote Last;
	bool bHasLast = false;

	static uint32 KeyOf(const FMcpQuote& Quote)
	{
		return (uint32(Quote.Depth) << 16) ^ uint32(Quote.Char);
	}

	void AdvanceTo(const FString& Text, int32 Target);

	const FMcpQuote* Enclosing() const;
};
}  // namespace McpSecretMaskScan
