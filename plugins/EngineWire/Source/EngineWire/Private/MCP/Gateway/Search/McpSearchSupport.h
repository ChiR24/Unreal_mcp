#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpUnknownActionGuide;

// search's own helpers (McpNativeGatewaySearch.cpp): filter checks, the guided error a rejected filter answers, a row's
// rendered size and the cursor's offset.
namespace McpSearchSupport
{
bool HasExactly(const TArray<FString>& Values, const FString& Value);
/** A rejected filter hands back the same search with that filter replaced by its closest declared value. */
TSharedPtr<FJsonObject> GuidedFilterError(const FString& ErrorCode, const FString& Message, const TCHAR* Dimension,
	const FString& Target, const TArray<FString>& Candidates, const FString& Domain);
/** A row is a reply, not a fingerprint: a confident hit's signature example (playRate 1.25) failed the whole search. */
bool RenderedLength(const TSharedPtr<FJsonObject>& View, int32& OutLength);
/** Where a guide only knows to search for the words of a name nothing carries, its suggestions become what that search finds: a caller
 *  that guessed blueprint.get_scs_property is told blueprint.get_scs and inspect.get_property without a second call. */
void SuggestBySearch(FMcpUnknownActionGuide& Guide);
/** The offset a nextCursor names, "c:<offset>": at most 9 digits, so the offset stays an int32. */
bool DecodeCursor(const FString& Cursor, int32& OutOffset);
} // namespace McpSearchSupport
