// McpNativeGatewayReceipt.h — semantic receipt and typed error envelope
//
// A receipt is discriminated by `status`, always names its capability, and an
// error carries the typed algebra (`kind` + `code`) rather than a bare string.
//
// The earlier gateway guidance fields (errorCode, suggestions, nextCall) are
// retained alongside the typed error so existing clients keep their guided
// recovery path, and a failed Unreal dispatch keeps its structured detail under
// `unrealDetail` instead of being flattened into a message.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpLiveStateRevisions.h"

struct FMcpGatewayExecutePlan;

struct FMcpSemanticError
{
	FString Kind;
	FString Code;
	FString GatewayCode;
	FString Message;
	FString Pointer;
	FString Option;
	FString Field;
	// Unreal's own error code when the handler refused the call (`handlerCode`
	// on the execution variant): the fixed algebra label stays
	// on Code, this names the specific reason.
	FString HandlerCode;
	// A real boolean carried on the typed error (kinds capability,
	// dispatch and execution), replacing the earlier Field="retryable" string
	// hack so retryability is a true boolean.
	bool bHasRetryable = false;
	bool bRetryable = false;
	// Stale-revision references, set only on a staleState error.
	FString CurrentRevision;
	FString ExpectedRevision;
	// Security-policy payload, each set only on its own kind:
	// authorization (requiredScope + grantedScopes) and consent (scope).
	FString RequiredScope;
	TArray<FString> GrantedScopes;
	FString ConsentScope;
	TArray<FString> Supported;
	// Set only on RESULT_TOO_LARGE, so a client learns by how much a response
	// overran.
	bool bHasResultChars = false;
	int64 ResultChars = 0;
	TSharedPtr<FJsonObject> UnrealDetail;
};

/** Who may read on through a result too large for one reply: the principal, capability and params of the call that
 *  produced it (McpNativeResultPages.cpp). */
struct FMcpPageOwner
{
	FString Principal;
	/** Its content path prefixes: what a kept result says has changed since is counted within them. Empty: the editor's. */
	TArray<FString> CallerPathPrefixes;
	FString CapabilityId;
	FString Fingerprint;
	/** The call's own routing (capability, or tool and action) and params, for the page block's continuation call. */
	TSharedPtr<FJsonObject> Call;
	/** The call's options.select and options.omit, when it had any: the continuation call repeats them, so a page read
	 *  with the page block's own call is trimmed as the first was (McpExecuteSelect::TrimOptions). */
	TSharedPtr<FJsonObject> ReadAs;
};

/** The characters one execute reply may hold before it is paged or refused (an image's own length is added to it). */
inline constexpr int32 McpReplyCharBudget = 100000;

/** The size a result's largest list pages at when the call sets no options.maxReplyChars, from successful execute
 *  replies over the plugin's live suites (1,511 replies: p50 230, p95 1,396, p99 4,749 characters): the p99, rounded up.
 *  At the p95 a page held two or three rows of a 100-actor list once the page block took its share, so a list took
 *  dozens of calls; here 99 replies in 100 go out whole and a longer one whose size is one top-level list comes a page
 *  at a time (a level's 100 actors in 10 pages). Anything that cannot page is sent whole up to McpReplyCharBudget. */
inline constexpr int32 McpReplyPageChars = 5000;

/** One page of such a result: the result with its array cut to what fits, and the page block (field, offset,
 *  returned, total; lists when several arrays page; cursor and nextCall while items remain). */
struct FMcpResultPage
{
	TSharedPtr<FJsonObject> Result;
	TSharedPtr<FJsonObject> Page;
};

/** The first page of an oversized result: its largest top-level array of two or more items, or with bAcrossArrays,
 *  when the rest is too large for that, every top-level array in turn. An array OutputSchema holds to a length
 *  (minItems, a tuple) is never sliced: it goes whole on every page. False when it cannot be paged (no such array,
 *  the rest alone too large, or one item too large for a reply of its own). */
bool McpFirstResultPage(const TSharedPtr<FJsonObject>& Result, int64 Budget, const FMcpPageOwner& Owner, FMcpResultPage& Out,
                        bool bAcrossArrays = false, const TSharedPtr<FJsonObject>& OutputSchema = nullptr);

/** The next page for a cursor, or why there is none: PAGE_CURSOR_EXPIRED (expired, read to the end or never issued)
 *  or PAGE_CURSOR_MISMATCH (another principal, capability or params). */
FString McpNextResultPage(const FString& Cursor, const FMcpPageOwner& Owner, int64 Budget, FMcpResultPage& Out);

// Per-request join keys + timing threaded onto every receipt so success and error
// envelopes carry the same correlation/request/idempotency ids and timing.
// RequestId is the canonicalized external MCP id (num:/str:),
// never the internal automation id; IdempotencyId is the client's
// options.idempotencyKey; StartTimeSeconds is FPlatformTime::Seconds() captured
// when the request began (0 => timing omitted).
struct FMcpReceiptContext
{
	FString CorrelationId;
	FString RequestId;

	/** The id the subsystem queue and SendAutomationResponse use for this call.
	 *  RequestId above is the CLIENT's JSON-RPC id ("num:8") and is what every
	 *  receipt reports; the queue keys on a GUID minted per dispatch. Anything
	 *  that has to pair a pre-dispatch decision with the response -- the consent
	 *  burn ledger does -- must key on THIS one or it will never find its entry.
	 */
	FString QueueRequestId;
	/** Whose call this is (McpCapabilityPrincipal::CallOwner of the session's principal): a refusal tells the caller's
	 *  own work (a Play its own call started) from another app's, and the ledger records it. */
	FString Caller;
	FString Client; // which of that app's sessions it is, by its own word (FMcpCapabilityPrincipal::Client)
	/** The session principal's content path prefixes: a receipt's liveRevisions are that reach's own, so a caller held
	 *  to paths never reads another team's edits in them (FMcpLiveStateRevisions::SnapshotFor). Empty: the editor's. */
	TArray<FString> CallerPathPrefixes;
	/** Caller, Client and CallerPathPrefixes from the session's principal. */
	void SetCaller(const FMcpCapabilityPrincipal& Principal)
	{
		Caller = McpCapabilityPrincipal::CallOwner(Principal);
		Client = Principal.Client;
		CallerPathPrefixes = Principal.AllowedPathPrefixes;
	}
	/** Whether the caller is held to content paths. */
	bool IsCallerHeld() const { return CallerPathPrefixes.Num() > 0; }
	FString IdempotencyId;
	FString IdempotencySlot;
	double StartTimeSeconds = 0.0;

	/** Live-state pins, carried to the game-thread gate that enforces them. */
	TMap<EMcpStateKind, int64> ExpectedRevisions;

	/** Receipt warnings the gateway found before dispatch (McpUnreadVariantParams). */
	TArray<FString> GatewayWarnings;

	/** resolvedFromAlias / migratedFrom of the request, copied onto every receipt (FMcpGatewayExecuteRequest). */
	TSharedPtr<FJsonObject> Provenance;

	/** Who may page through this call's result when it is too large for one reply; unset, it is refused instead. */
	TSharedPtr<FMcpPageOwner> PageOwner;

	/** options.aggregate: a list of the result counted instead of sent (Request/McpExecuteAggregate.h); unset, none. */
	TSharedPtr<FJsonObject> Aggregate;

	/** The call's options when they carry select or omit (Request/McpExecuteSelect.h); unset, the data goes out whole. */
	TSharedPtr<FJsonObject> Shape;

	/** The call's validated params, which a write's read-back is compared with (Request/McpExecuteVerify.h). */
	TSharedPtr<FJsonObject> Params;
};

FMcpSemanticError McpValidationError(const FString& GatewayCode, const FString& Message, const FString& Pointer = FString());
FMcpSemanticError McpOptionError(const FString& Option, const TArray<FString>& Supported, const FString& Message);
FMcpSemanticError McpRangeError(const FString& Field, const FString& Message);
FMcpSemanticError McpExecutionError(const FString& GatewayCode, const FString& Message, bool bRetryable);
FMcpSemanticError McpUnrealExecutionError(const FString& Message, const TSharedPtr<FJsonObject>& UnrealDetail);
// Plan-class constructors of the typed error algebra.
FMcpSemanticError McpCapabilityError(const FString& GatewayCode, const FString& Code, const FString& Message, bool bRetryable);
FMcpSemanticError McpDispatchError(const FString& GatewayCode, const FString& Code, const FString& Message, bool bRetryable);
FMcpSemanticError McpOutputError(const FString& Code, const FString& Message, const FString& Pointer = FString());
FMcpSemanticError McpStaleStateError(const FString& Message, const FString& CurrentRevision, const FString& ExpectedRevision);

/** Order-independent SHA-256 digest of the post-normalization params;
 *  the ledger conflicts a key replayed with different effective arguments. */
FString McpCanonicalFingerprint(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params);

/** Settle one ledger slot from the completed receipt at the single
 *  completion funnel — success is recorded for replay, anything else releases
 *  the slot so the key stays retryable. A blank slot is a no-op. */
void McpSettleIdempotency(const FString& Slot, bool bSuccess, const TSharedPtr<FJsonObject>& Receipt);

/** Claim the call's idempotency key (Context.IdempotencyId, set) before anything runs. Returns the receipt to send
 *  instead of running: the earlier call's own, replayed, when it finished; IDEMPOTENCY_CONFLICT while it still runs or
 *  when the key came with other params; else the editor-state refusal validation put off (Plan.EditorStateRefusal).
 *  Null means run: a fresh claim's slot is then on Context.IdempotencySlot. */
TSharedPtr<FJsonObject> McpClaimIdempotencyKey(const FString& PrincipalIdentity, const FString& Fingerprint,
	const FMcpGatewayExecutePlan& Plan, FMcpReceiptContext& Context);

/** Loop guard: the refusal message when this exact call (the owner's principal and
 *  params fingerprint) already failed with the same words McpLoopLimit times in a row within a minute, else empty. */
FString McpLoopGuardRefusal(const TSharedPtr<FMcpPageOwner>& Owner);

/** Records a dispatched call's outcome at the completion funnel, Words its message: a failure extends or starts its streak; a
 *  success, another call or a failure that names a passing moment (a dialog, a timeout, a stale pin, consent) ends it. */
void McpLoopGuardNote(const TSharedPtr<FMcpPageOwner>& Owner, bool bSuccess, const FString& ErrorCode, const FString& Words);

/** Error receipt. Guidance (suggestions/nextCall/etc.) is merged in when supplied. */
TSharedPtr<FJsonObject> McpBuildErrorReceipt(
	const FString& CapabilityId, const FMcpSemanticError& Error,
	const FMcpReceiptContext& Context, const TSharedPtr<FJsonObject>& Guidance = nullptr);

/** Success receipt carrying the validated handler payload as `data`. The raw
 *  handler result (when supplied) is mined for reusable handles/changes/task. */
TSharedPtr<FJsonObject> McpBuildSuccessReceipt(
	const FString& CapabilityId, const TSharedPtr<FJsonObject>& Data,
	const FMcpReceiptContext& Context, const TSharedPtr<FJsonObject>& RawResult = nullptr,
	const FString& Message = FString());

/** Human-readable one-line summary used as the MCP text content. */
FString McpReceiptMessage(const TSharedPtr<FJsonObject>& Receipt);

/**
 * McpReceiptMessage of a refusal whose words go on inside another handler's reply (a script's step, a replayed audit).
 * A failed reply's message is searched for host paths, and the JSON pointer a schema refusal names its parameter by
 * reads as one: "/edit is not an allowed value" reached the caller as "[path redacted] is not an allowed value", with
 * the parameter it was about gone. The pointer is written as the parameter it names instead: 'edit',
 * 'operations.0.type'.
 */
FString McpRefusalMessageForReply(const TSharedPtr<FJsonObject>& Refusal);

/** True when the receipt reports `status: "success"`. */
bool McpReceiptSucceeded(const TSharedPtr<FJsonObject>& Receipt);
