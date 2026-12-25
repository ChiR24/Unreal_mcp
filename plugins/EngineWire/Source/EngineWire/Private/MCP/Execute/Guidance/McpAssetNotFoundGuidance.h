#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A call refused while an asset path it was given (any argument named ...Path, or asset) names no asset answered only
// with the handler's own words, so a model that guessed a path, or a user's name for an asset, had to search the
// content browser next. The refusal now names the path that is missing and the assets whose names come nearest.
namespace McpAssetNotFoundGuidance
{
/** The long package names among Arguments' path values that name no package on disk or in memory. */
TArray<FString> MissingPaths(const TSharedPtr<FJsonObject>& Arguments);
/** Of Names (a name, and what stands for it in the answer), up to Max whose name comes nearest Wanted: case, separators, the
 *  usual prefixes such as WBP_ or SM_ and leading zeros ignored, nearest first; those holding it, or held by it, before edit
 *  distance. */
TArray<FString> NearNames(const FString& Wanted, const TArray<TPair<FString, FString>>& Names, int32 Max);
/** Up to Max object paths of the assets whose names come nearest Wanted's last path segment (NearNames). Only assets the
 *  active caller may reach (McpCapabilityPrincipal::ActiveRequestPermitsPath). */
TArray<FString> Nearest(const FString& Wanted, int32 Max = 5);
/** On a Receipt refused as not found (an errorCode holding NOT_FOUND or LOAD_FAILED, or INVALID_ASSET), for each missing
 *  path: a suggestion naming it and its nearest assets, under similarAssets. */
void Add(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments);
/** What Add, and McpActorNotFoundGuidance's, tell of a call refused with this Code, as sentences to put behind its message:
 *  a script's step is answered in one line of text. Empty when there is nothing to tell. */
FString Hint(const FString& Code, const TSharedPtr<FJsonObject>& Arguments);
} // namespace McpAssetNotFoundGuidance
