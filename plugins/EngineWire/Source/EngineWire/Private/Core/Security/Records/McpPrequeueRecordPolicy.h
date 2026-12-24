// Copyright (c) 2025 EngineWire Contributors
//
// What a capability record's own fields demand of a call, read for the pre-queue demand (McpPrequeueDemand.cpp):
// whether a sent parameter asks for anything, whether the record declares a content path, and what refuses the call to
// a caller held to content paths (policy.heldCallers, src/tools/catalog/capabilities/records/held-callers.ts).
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

struct FMcpCapabilityDemand;
struct FMcpCapabilityRecord;

namespace McpPrequeueRecordPolicy
{
// A parameter sent as nothing asks for nothing: false (replace false removes no node), null, or an empty list or object
// (save_recipe's destructive [] lists no step). Any other value asks, a string or a number included, so "false" does.
bool AsksFor(const TSharedPtr<FJsonValue>& Sent);

// The input parameters of a record that the call's dispatched action reads. A folded family (routing.dispatchBy) runs one
// variant, which reads only the parameters it declares: one that declaredBy lists for other variants alone is read by
// nothing that runs (a decoy sequencePath beside queue_render). Any other record reads every parameter it declares. The
// variant is the one a named action IS (the bridge runs its sub-action as sent, native /mcp the action its gateway
// resolved), never the one the selector would pick, since the bridge does not route by the selector; an old name the fold
// took in is the variant it pins, or the selector's default (create_blackboard_asset reads path, never the savePath that
// only the family's create reads). bKnown is false when the schema is missing or unreadable, or a fold's named actions
// are none of its variants: then nothing is narrowed.
struct FDispatchedParams
{
	bool bKnown = false;
	// Read by the dispatched action (by every one, should the named actions be two variants).
	TArray<FString> Names;
	// Some dispatched variant reads a content path (IsPathParameterKey).
	bool bReadsPath = false;
};
FDispatchedParams DispatchedParams(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions);

// Does this capability declare somewhere to write? Answered from the record's own input schema with the key predicate
// payload collection uses (McpCapabilityAuthorization::IsPathParameterKey), so "path parameter" means one thing on both
// sides of the gate. True when the schema is missing or unreadable (fail closed). With Dispatched known, only the
// parameters the dispatched action reads count: a fold's variant that names no content path declares none.
bool DeclaresPathParameter(const FMcpCapabilityRecord& Record, const FDispatchedParams& Dispatched = FDispatchedParams());

// Where the dispatched action writes, as far as its parameters say, onto the demand: whether it declares a path
// (bDeclaresPathParameter), and which parameters an in-prefix target must be under to show it (TargetParams, for
// CheckPathCoverage). Called once for each candidate record, bFirst for the first: over several, a target counts only
// under a parameter every one that is known reads, and any one declaring a path demands it.
void NoteDispatchedParams(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions, bool bFirst,
                          FMcpCapabilityDemand& InOutDemand);

// What refuses this call to a caller held to content paths, for FMcpCapabilityDemand::HeldRefusedBy; empty when nothing
// does. Actions are the sub-actions the request names (the one NormalizeAction resolves, and the one a server route
// resolved): any one that the record lists refuses, and each also counts as the fold member its selector picks and, for
// an old name, as the variant it stands for.
//   - heldCallers "refused" (or a stance this build does not know): the capability id.
//   - heldCallers "confined": "<id> action <name>" for an action under heldRefusedActions, or "<id> with <param>" for a
//     parameter under heldRefusedParams that the call asks for (AsksFor).
//   - no stance: the capability id when the record changes something (not a read at the read scope), is not Admin
//     (no caller held to paths holds Admin) and the action it dispatches declares no content path (DispatchedParams), as
//     an extension record from before the field, or a fold's variant that names none.
FString HeldCallerRefusal(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions,
                          const TSharedPtr<FJsonObject>& Payload);
} // namespace McpPrequeueRecordPolicy
