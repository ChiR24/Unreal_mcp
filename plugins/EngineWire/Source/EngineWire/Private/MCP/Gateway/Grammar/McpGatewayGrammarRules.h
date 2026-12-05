#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// The GBNF rule builder behind McpGatewayGrammar.h (McpGatewayGrammarRules.cpp).
namespace McpGatewayGrammar
{
namespace Detail
{
/** A GBNF literal holding Text exactly. */
FString Literal(const FString& Text);

// Rules named from a hint, one per distinct body: two properties of one shape share their rule.
class FGrammar
{
public:
	FString Rule(const FString& Hint, const FString& Body);

	/** The rule matching one value of Schema. */
	FString Value(const TSharedPtr<FJsonObject>& Schema, const FString& Hint);

	FString Text(const FString& Root) const;

private:
	TMap<FString, FString> ByBody;
	TSet<FString> Taken;
	TArray<TPair<FString, FString>> Rules;

	static bool IsShared(const FString& Name);

	FString Typed(const TSharedPtr<FJsonObject>& Schema, const FString& Type, const FString& Hint);

	FString Array(const TSharedPtr<FJsonObject>& Schema, const FString& Hint);

	// Members in one order: required first (the required order), then optional (declaration order). A requiredOneOf
	// group none of whose names is required makes the chain carry whether a group member was sent yet, and refuse to
	// end before one was.
	FString Object(const TSharedPtr<FJsonObject>& Schema, const FString& Hint);

	static TArray<FString> ReadStrings(const TSharedPtr<FJsonObject>& Schema, const TCHAR* Field);
};
} // namespace Detail
} // namespace McpGatewayGrammar
