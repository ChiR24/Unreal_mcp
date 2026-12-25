#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpValidateDelta
{
/**
 * What is wrong with the assets the request RequestId changed, in this bracket or in earlier ones (Result's changedPackages),
 * as they are when it answers: a Blueprint that does not compile, what is left unsaved, and the engine's Data Validation, as
 * the editor runs it when it saves an asset. Each goes into Result's warnings. Only assets already loaded are checked; nothing loads.
 * The change watch says the same of the actors a call changed (placement, Map Check).
 */
void AddWarnings(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);
} // namespace McpValidateDelta
