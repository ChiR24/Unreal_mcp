#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;

/** The next call for a call whose choice (the selector of a family) is none the family has, and what the refusal says of it.
 *  In a family that only reads, a word that names a field one of its choices answers with (get_blueprint info "variables") is
 *  read by that choice. Any other is often what another capability does (who uses an asset, asked of query_asset, is
 *  inspect_asset's), so it is searched for with the family's noun and told what that finds. Null when the call sends no choice, or a slip of one there
 *  is, which the refusal lists. */
TSharedPtr<FJsonObject> McpWrongChoiceNextCall(const FMcpCapabilityRecord& Record, const FString& ParentTool, const FString& Action,
	const TSharedPtr<FJsonObject>& Sent, FString& OutHint);
