#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Ranking behind the gateway's "Undeclared parameter" text.
//
// A wrong parameter name is usually a synonym rather than a typo, so substring
// matching alone drew no "did you mean" for propertyValue when the caller sent
// defaultValue, and the alphabetical truncation then spent all 24 listed slots
// on names beginning with 'a' while dropping the one that would have worked.
// Affinity counts a shared camelCase token as well as a substring match, and
// the scoring names are listed first so truncation keeps the plausible ones.
namespace McpParameterHints
{
// camelCase -> lowercase word tokens: "propertyValue" -> { "property", "value" }.
// Splits on a lower/digit followed by an upper
// and on any run of non-alphanumeric characters.
inline TArray<FString> ParameterNameTokens(const FString& Name)
{
	auto IsAsciiAlnum = [](TCHAR Ch) {
		return (Ch >= TEXT('a') && Ch <= TEXT('z')) || (Ch >= TEXT('A') && Ch <= TEXT('Z')) ||
		       (Ch >= TEXT('0') && Ch <= TEXT('9'));
	};
	auto IsAsciiUpper = [](TCHAR Ch) { return Ch >= TEXT('A') && Ch <= TEXT('Z'); };
	auto IsAsciiLowerOrDigit = [](TCHAR Ch) {
		return (Ch >= TEXT('a') && Ch <= TEXT('z')) || (Ch >= TEXT('0') && Ch <= TEXT('9'));
	};
	TArray<FString> Tokens;
	FString Current;
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		const TCHAR Ch = Name[Index];
		if (!IsAsciiAlnum(Ch))
		{
			if (!Current.IsEmpty()) { Tokens.Add(Current); Current.Reset(); }
			continue;
		}
		if (Index > 0 && IsAsciiUpper(Ch) && IsAsciiLowerOrDigit(Name[Index - 1]) && !Current.IsEmpty())
		{
			Tokens.Add(Current);
			Current.Reset();
		}
		Current.AppendChar(FChar::ToLower(Ch));
	}
	if (!Current.IsEmpty()) { Tokens.Add(Current); }
	return Tokens;
}

// 2 for a substring match in either direction, +1 for any shared token. 0 means
// the name has nothing to do with what the caller sent.
inline int32 ParameterNameAffinity(
	const FString& Name, const FString& LowerKey, const TArray<FString>& KeyTokens)
{
	const FString Lower = Name.ToLower();
	int32 Score = (Lower.Contains(LowerKey) || LowerKey.Contains(Lower)) ? 2 : 0;
	for (const FString& Token : ParameterNameTokens(Name))
	{
		if (KeyTokens.Contains(Token)) { ++Score; break; }
	}
	return Score;
}

// Returns Declared reordered so related names come first, and fills OutHint with
// the "did you mean 'x'; " prefix when anything scored. Declared must already be
// case-sensitively sorted; ties fall back to shortest-then-byte-order.
inline TArray<FString> RankParameterNames(
	const FString& Key, const TArray<FString>& Declared, FString& OutHint)
{
	const FString LowerKey = Key.ToLower();
	const TArray<FString> KeyTokens = ParameterNameTokens(Key);
	TArray<FString> Near;
	TArray<FString> Rest;
	for (const FString& Name : Declared)
	{
		if (ParameterNameAffinity(Name, LowerKey, KeyTokens) > 0) { Near.Add(Name); }
		else { Rest.Add(Name); }
	}
	Near.Sort([&LowerKey, &KeyTokens](const FString& A, const FString& B) {
		const int32 ScoreA = ParameterNameAffinity(A, LowerKey, KeyTokens);
		const int32 ScoreB = ParameterNameAffinity(B, LowerKey, KeyTokens);
		if (ScoreA != ScoreB) { return ScoreA > ScoreB; }
		return A.Len() != B.Len() ? A.Len() < B.Len() : A.Compare(B, ESearchCase::CaseSensitive) < 0;
	});
	OutHint = Near.Num() > 0 ? FString::Printf(TEXT("did you mean '%s'; "), *Near[0]) : FString();
	TArray<FString> Ranked = MoveTemp(Near);
	Ranked.Append(Rest);
	return Ranked;
}

// A key that is one of a declared parameter's values (motion for readMode) is that parameter set to it: the list named
// readMode and never said motion was one of its values. The first such parameter of Declared, the value as the schema
// spells it; empty when none.
inline FString EnumValueHint(const FString& Key, const TSharedPtr<FJsonObject>& Properties, const TArray<FString>& Declared)
{
	for (const FString& Name : Declared)
	{
		const TSharedPtr<FJsonObject>* Schema = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Properties.IsValid() || !Properties->TryGetObjectField(Name, Schema) || !Schema ||
		    !(*Schema)->TryGetArrayField(TEXT("enum"), Values) || !Values)
		{
			continue;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			FString Text;
			if (Value.IsValid() && Value->TryGetString(Text) && Text.Equals(Key, ESearchCase::IgnoreCase))
			{
				return FString::Printf(TEXT("did you mean %s: '%s'; "), *Name, *Text);
			}
		}
	}
	return FString();
}

// A field of the call itself put inside params (a small model sent consent there): the whole message, saying where it
// goes; empty for any other key.
inline FString EnvelopeFieldHint(const FString& Key)
{
	// The parameters wrapped twice ({lookup, params: {assetPath}}): the list of allowed names read as names to put
	// beside it, and the same call came back with another path. Worded for any depth: a batch step is wrapped the same way.
	if (Key.Equals(TEXT("params"), ESearchCase::CaseSensitive))
	{
		return TEXT("Undeclared parameter 'params': the parameters are not wrapped in a second params object. Move the keys "
			"it holds one level up, in its place");
	}
	for (const TCHAR* Field : {TEXT("consent"), TEXT("options"), TEXT("capability"), TEXT("tool"), TEXT("operation")})
	{
		if (Key.Equals(Field, ESearchCase::CaseSensitive))
		{
			return FString::Printf(TEXT("Undeclared parameter '%s': it is a field of the call, not a parameter. Send it at the "
				"top level of the call, beside params, not inside params"), *Key);
		}
	}
	return FString();
}
}
