// McpNativeGatewayValidation.h — canonical execute validation for the unreal gateway
//
// Stage order is normative: resolve form and alias, with the options checked there -> read-only tool (unreal_look
// runs reads only) -> registry -> dynamic enabled state -> defaults -> exact per-action
// input schema and string lengths -> availability (build gate, editor state) -> a pinned
// expectedCatalogRevision. Under an idempotency key the editor-state refusal is held until the key's earlier call
// has been looked up (it answers first), so a stale catalog pin is answered before it. Nothing reaches the subsystem
// queue until every stage passes.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/McpLiveStateRevisions.h"

class FMcpToolRegistry;
class FMcpDynamicToolManager;
struct FMcpReceiptContext;

struct FMcpGatewayExecutePlan
{
	FString CapabilityId;
	FString ParentTool;

	/** Client-facing action carried in the payload, not routing.dispatchAction. */
	FString LegacyAction;

	/** Automation action on the wire, resolved from the registry dispatch pattern. */
	FString DispatchAction;

	TSharedPtr<FJsonObject> Arguments;
	TSharedPtr<FJsonObject> OutputSchema;

	/**
	 * Client live-state pins, parsed but deliberately NOT compared here. The
	 * comparison belongs on the game thread immediately before mutation; a
	 * transport-thread comparison would be stale by dispatch time.
	 */
	TMap<EMcpStateKind, int64> ExpectedRevisions;

	/** Parameters the call sent that only other variants of its folded family read. */
	TArray<FString> Warnings;

	/**
	 * The refusal for what the editor is doing now (Play, a Live Coding compile), put off when the call carries an
	 * idempotency key: McpClaimIdempotencyKey sends it unless the key's earlier call answers for this one.
	 */
	TSharedPtr<FJsonObject> EditorStateRefusal;

	/** options.afterPlay: the call waits in the queue while Play runs (McpPlaySession::RunAfterPlay) instead of being refused. */
	bool bAfterPlay = false;
};

/**
 * Validate one gateway execute payload.
 *
 * Returns nullptr when OutPlan is ready to dispatch; otherwise returns the
 * semantic error receipt to send back unchanged. Rejects unknown capabilities,
 * ambiguous aliases, conflicting request forms, disabled capabilities,
 * unsupported options, and any input the exact per-action schema refuses.
 * Context gains the request's provenance once it resolves, so every receipt carries it.
 */
TSharedPtr<FJsonObject> ValidateAndResolveGatewayExecute(
	const TSharedPtr<FJsonObject>& GatewayParams,
	const FMcpToolRegistry& Registry, const FMcpDynamicToolManager& ToolManager,
	FMcpReceiptContext& Context, FMcpGatewayExecutePlan& OutPlan);

/**
 * Project a handler result to the capability's declared output fields.
 *
 * Keeps only the
 * declared output properties, reading each from the result root and then from
 * its nested `data` payload. Undeclared native transport/verification fields are
 * dropped so a real success payload can never violate its closed output schema.
 */
TSharedPtr<FJsonObject> McpProjectCanonicalOutput(
	const TSharedPtr<FJsonObject>& Result, const TSharedPtr<FJsonObject>& OutputSchema);

/**
 * The handler result with its `data` payload's fields beside the root's (a root field wins, as in the projection) and
 * no `data` wrapper; Result itself when it has no payload. A handler answering through the standard envelope
 * ({success, data, warnings}) keeps its lists in `data`, where options.aggregate and paging, which pick a top-level
 * list, did not look.
 */
TSharedPtr<FJsonObject> McpLiftReplyPayload(const TSharedPtr<FJsonObject>& Result, const TSharedPtr<FJsonObject>& OutputSchema = nullptr);

/**
 * Validate a projected canonical output against the capability output schema.
 *
 * Returns nullptr when the canonical output conforms; otherwise the error
 * receipt. The raw handler payload is preserved on the error as structured
 * Unreal detail so a schema violation never discards what Unreal reported.
 */
TSharedPtr<FJsonObject> ValidateGatewayExecuteOutput(
	const FString& CapabilityId, const TSharedPtr<FJsonObject>& OutputSchema,
	const TSharedPtr<FJsonObject>& CanonicalOutput, const TSharedPtr<FJsonObject>& RawResult,
	const FMcpReceiptContext& Context);

