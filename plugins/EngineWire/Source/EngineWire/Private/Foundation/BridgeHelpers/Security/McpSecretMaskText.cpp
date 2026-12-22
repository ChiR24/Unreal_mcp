#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMaskScan.h"

// Masking credential values in free text: after a credential name (token=..., "password": "...") and after Bearer.

namespace McpSecretMaskText
{
using namespace McpSecretMaskScan;

// Skip an optional `Bearer ` auth scheme so `Authorization: Bearer <token>` masks
// the TOKEN, not the scheme word (the earlier form left the credential exposed).
void SkipOptionalBearerScheme(const FString& Text, int32& Cursor)
{
	static const FString Scheme(TEXT("Bearer"));
	if (!Text.Mid(Cursor, Scheme.Len()).Equals(Scheme, ESearchCase::IgnoreCase))
	{
		return;
	}
	const int32 AfterScheme = Cursor + Scheme.Len();
	if (AfterScheme < Text.Len() && FChar::IsWhitespace(Text[AfterScheme]))
	{
		Cursor = AfterScheme;
		while (Cursor < Text.Len() && FChar::IsWhitespace(Text[Cursor]))
		{
			++Cursor;
		}
	}
}

// An Authorization header's scheme word (IANA's registry, and NTLM, AWS4-HMAC-SHA256, Token, ApiKey seen in the wild;
// Bearer is skipped for every marker) is kept and the credential after it masked. Any other first word may be the
// credential itself, so it is masked with the rest. The word must be followed by blanks and something more.
void SkipAuthorizationScheme(const FString& Text, int32& Cursor)
{
	static const TSet<FString> Schemes = {
		TEXT("basic"), TEXT("concealed"), TEXT("digest"), TEXT("dpop"), TEXT("gnap"), TEXT("hoba"), TEXT("mutual"),
		TEXT("negotiate"), TEXT("oauth"), TEXT("privatetoken"), TEXT("scram-sha-1"), TEXT("scram-sha-256"), TEXT("vapid"),
		TEXT("ntlm"), TEXT("aws4-hmac-sha256"), TEXT("token"), TEXT("apikey")};
	int32 End = Cursor;
	while (End < Text.Len() && (FChar::IsAlnum(Text[End]) || Text[End] == '-' || Text[End] == '_'))
	{
		++End;
	}
	int32 After = End;
	while (After < Text.Len() && (Text[After] == ' ' || Text[After] == '\t'))
	{
		++After;
	}
	FMcpQuote Quote;
	if (End > Cursor && After > End && After < Text.Len() && !IsLineEndAt(Text, After) && !ReadQuoteAt(Text, After, Quote)
		&& Schemes.Contains(Text.Mid(Cursor, End - Cursor).ToLower()))
	{
		Cursor = After;
	}
}

// A value that is the whole "[REDACTED]" is masked already. The start of it ("[RED") is not: a credential can be those
// very characters, so it is masked like any other value.
bool IsMaskedAlready(const FString& Text, int32 Start, int32 End)
{
	static const FString Marker(TEXT("[REDACTED]"));
	return End - Start == Marker.Len() && FCString::Strncmp(*Text + Start, *Marker, Marker.Len()) == 0;
}

// Mask the value token following `Marker`. In
// assignment mode the marker may be followed by an optional quote, then a ':'/'='
// separator, then an optional quote and an optional `Bearer ` scheme, then the
// value. In Bearer mode the marker must sit at a word boundary and be followed by
// whitespace. A value that opened with a quote runs to its closing quote, which
// survives, so JSON stays intact; any other value stops at whitespace or a quote.
// The run is replaced by [REDACTED]. An
// Authorization header's credential can hold blanks and quoted values (Digest's
// comma list), so after its scheme word it runs as HeaderCredentialEnd says.
// The text is copied once per marker, not once per value: a file of many short
// values used to cost a copy of the whole text for each.
void MaskAfterMarker(FString& Text, const FString& Marker, bool bAssignment)
{
	const bool bHeader = bAssignment && Marker.Equals(TEXT("authorization"), ESearchCase::IgnoreCase);
	FString Out;
	bool bChanged = false;
	int32 Copied = 0;
	int32 Search = 0;
	FMcpLineQuotes LineQuotes;
	while (Search < Text.Len())
	{
		const int32 Found = Text.Find(Marker, ESearchCase::IgnoreCase, ESearchDir::FromStart, Search);
		if (Found == INDEX_NONE)
		{
			break;
		}
		int32 Cursor = Found + Marker.Len();
		bool bMatched = false;
		if (bAssignment)
		{
			FMcpQuote NameQuote;
			SkipOptionalQuote(Text, Cursor, NameQuote);
			while (Cursor < Text.Len() && (Text[Cursor] == ' ' || Text[Cursor] == '\t'))
			{
				++Cursor;
			}
			if (Cursor < Text.Len() && (Text[Cursor] == ':' || Text[Cursor] == '='))
			{
				// An operator of several characters (==, =>, :=) is one separator, its last ones no part of the value.
				do
				{
					++Cursor;
				} while (Cursor < Text.Len() && (Text[Cursor] == '=' || Text[Cursor] == '>'));
				bMatched = true;
			}
		}
		else
		{
			const bool bBoundary = (Found == 0) || !FChar::IsAlnum(Text[Found - 1]);
			bMatched = bBoundary && Cursor < Text.Len() && FChar::IsWhitespace(Text[Cursor]);
		}
		if (bMatched)
		{
			while (Cursor < Text.Len() && FChar::IsWhitespace(Text[Cursor]))
			{
				++Cursor;
			}
			FMcpQuote Opening;
			bool bOpened = false;
			if (bAssignment)
			{
				bOpened = SkipOptionalQuote(Text, Cursor, Opening);
				const int32 BeforeScheme = Cursor;
				SkipOptionalBearerScheme(Text, Cursor);
				if (bHeader && Cursor == BeforeScheme)
				{
					SkipAuthorizationScheme(Text, Cursor);
				}
			}
			const int32 ValueStart = Cursor;
			LineQuotes.AdvanceTo(Text, ValueStart);
			// The string the value sits in, if any: escapes are read only inside one (ReadsEscapes).
			const FMcpQuote* Within = bOpened ? &Opening : LineQuotes.Enclosing();
			// A value that opened with a quote runs to its closing quote: blanks and escaped quotes are part of it.
			if (bHeader)
			{
				Cursor = HeaderCredentialEnd(Text, ValueStart, Within, ReadsEscapes(Within));
			}
			else
			{
				Cursor = bOpened ? QuotedValueEnd(Text, ValueStart, Opening) : PlainValueEnd(Text, ValueStart, ReadsEscapes(Within));
			}
			if (Cursor > ValueStart && !IsMaskedAlready(Text, ValueStart, Cursor))
			{
				if (!bChanged)
				{
					Out.Reserve(Text.Len());
					bChanged = true;
				}
				Out.AppendChars(*Text + Copied, ValueStart - Copied);
				Out += TEXT("[REDACTED]");
				Copied = Cursor;
				Search = Cursor;
				continue;
			}
			if (Cursor > ValueStart)
			{
				Search = Cursor;
				continue;
			}
		}
		Search = Found + Marker.Len();
	}
	if (bChanged)
	{
		Out.AppendChars(*Text + Copied, Text.Len() - Copied);
		Text = MoveTemp(Out);
	}
}
}  // namespace McpSecretMaskText

FString McpMaskSecrets(const FString& Value)
{
	if (Value.IsEmpty())
	{
		return Value;
	}
	FString Text = Value;
	static const TArray<FString> Keywords = {
		TEXT("token"), TEXT("secret"), TEXT("password"), TEXT("passwd"), TEXT("pwd"),
		TEXT("api_key"), TEXT("api-key"), TEXT("apikey"), TEXT("authorization")};
	for (const FString& Keyword : Keywords)
	{
		McpSecretMaskText::MaskAfterMarker(Text, Keyword, true);
	}
	McpSecretMaskText::MaskAfterMarker(Text, TEXT("Bearer"), false);
	return Text;
}

