#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpBlueprintGraphHandlers
{
// The Blueprint-callable functions that do what Request says in plain words, best first and at most Max, into OutFound
// (functions, hasMore, and nodeHints when the words name a node): only what an object of MemberClass calls on itself
// when it is given. OutMessage says what was found. False, with the refusal in OutMessage, when no word of Request says
// what a node does or MemberClass is no class.
bool FindBlueprintFunctions(const FString& Request, const FString& MemberClass, int32 Max, const TSharedPtr<FJsonObject>& OutFound, FString& OutMessage);
}
