#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A write's diff: what each property it wrote held before, set against what it holds after, so a reply says which
// writes changed anything, and from what, without a read before the call or a comparison after it (McpPropWriteDiff.cpp).
namespace McpPropertyDiff
{
/** before (the value the write replaced) when the write changed it, else unchanged: true. */
void AddWriteDiff(FJsonObject& Reply, const TSharedPtr<FJsonValue>& Before, bool bChanged);

/** What each of Keys (a name or dotted path, as a properties bag takes it) reads on Object before a write. */
struct FSnapshot
{
	TArray<FString> Keys;
	TArray<FString> Texts;
	TArray<TSharedPtr<FJsonValue>> Values; // null where a key names no property the diff can compare
};
FSnapshot Take(UObject* Object, const TArray<FString>& Keys);

/** One row per key of Before, as set_property's properties rows: {propertyName, applied, value read back, and before or
 *  unchanged}. A key that applied is one Applied names. */
TArray<TSharedPtr<FJsonValue>> Rows(UObject* Object, const FSnapshot& Before, const TArray<FString>& Applied);
}
