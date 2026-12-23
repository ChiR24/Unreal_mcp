// Copyright (c) 2025 EngineWire Contributors
//
// What a capability record's own fields demand of a call, read for the pre-queue demand (McpPrequeueDemand.cpp):
// whether a sent parameter asks for anything, whether the record declares a content path, and what refuses the call to
// a caller held to content paths (policy.heldCallers, src/tools/catalog/capabilities/records/held-callers.ts).
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpCapabilityRecord;

namespace McpPrequeueRecordPolicy
{
// A parameter sent as nothing asks for nothing: false (replace false removes no node), null, or an empty list or object
// (save_recipe's destructive [] lists no step). Any other value asks, a string or a number included, so "false" does.
bool AsksFor(const TSharedPtr<FJsonValue>& Sent);

// Does this capability declare somewhere to write? Answered from the record's own input schema with the key predicate
// payload collection uses (McpCapabilityAuthorization::IsPathParameterKey), so "path parameter" means one thing on both
// sides of the gate. True when the schema is missing or unreadable (fail closed).
bool DeclaresPathParameter(const FMcpCapabilityRecord& Record);

// What refuses this call to a caller held to content paths, for FMcpCapabilityDemand::HeldRefusedBy; empty when nothing
// does. Actions are the sub-actions the request names (the one NormalizeAction resolves, and the one a server route
// resolved): any one that the record lists refuses, and each also counts as the fold member its selector picks.
//   - heldCallers "refused" (or a stance this build does not know): the capability id.
//   - heldCallers "confined": "<id> action <name>" for an action under heldRefusedActions, or "<id> with <param>" for a
//     parameter under heldRefusedParams that the call asks for (AsksFor).
//   - no stance: the capability id when the record changes something (not a read at the read scope), is not Admin
//     (no caller held to paths holds Admin) and declares no content path, as an extension record from before the field.
FString HeldCallerRefusal(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions,
                          const TSharedPtr<FJsonObject>& Payload);
} // namespace McpPrequeueRecordPolicy
