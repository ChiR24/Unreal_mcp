#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#include "Foundation/McpCapabilityAuthorization.h"

// Pre-queue authorization gate — the ONE place both transports ask
// "may this principal run this request?" before anything is enqueued.
//
// It lives in Core because it is the only layer allowed to see all three of the
// canonical capability catalogue (MCP/Gateway), the console-command
// policy (Domains) and the shared Foundation predicates. Foundation stays free
// of those dependencies so its predicates remain unit-testable in isolation.
//
// Every refusal here happens BEFORE UEngineWireSubsystem::
// QueueAutomationRequest, so a refused request performs no editor work at all.
// The existing in-handler checks (console-command blocklist, path sanitizers)
// are deliberately left in place as post-queue defence in depth.

struct FMcpPrequeueRequest
{
	const FMcpCapabilityPrincipal* Principal = nullptr;

	// Set only when the SERVER resolved an exact capability (native /mcp knows
	// Plan.CapabilityId). Never populated from a client-supplied field, because a
	// client could otherwise name a cheap capability to lower its own demand.
	FString CapabilityId;

	// The WebSocket envelope's `action`: a dispatch target such as
	// "control_actor", not necessarily a capability id.
	FString DispatchAction;

	// The handler action the SERVER resolved for the call (a gateway plan's LegacyAction: native /mcp, script steps,
	// reprove), which the payload's subAction only carries after the gate. Never from a client field. A held caller's
	// refusal of a folded action is looked up by it as well as by the one NormalizeAction resolves.
	FString ResolvedAction;

	TSharedPtr<FJsonObject> Payload;

	// The automation_request envelope sibling. Re-validated here; the plugin
	// never trusts a client to have checked it.
	TSharedPtr<FJsonObject> Consent;

	// Set by native /mcp, whose describe mints every grant's nonce: a grant's nonce must be one the ledger issued for
	// CapabilityId (Core/Security/McpConsentLedger.h). The WebSocket door has no describe and leaves it false.
	bool bRequireIssuedNonce = false;

	// False for a discovery request (native resources/*, prompts/*, tools/list),
	// which consumes the principal's request budget but not its tool-call budget.
	// This is what makes MaxRequestsPerMinute and MaxToolCallsPerMinute distinct
	// settings rather than a collapsed min().
	bool bIsToolCall = true;

	// Correlates the grant this request burns with the response it eventually
	// sends, so a refusal can hand the grant back.
	FString RequestId;
};

namespace McpPrequeueGate
{
// Resolve what the request demands from the canonical catalogue.
//
// FAIL-CLOSED by construction: an action with no catalogue match demands Admin,
// so a raw WebSocket client naming an unknown or misspelled action is refused
// unless it holds Admin. When several records are consistent with what the
// client sent, the STRICTEST demand among them wins, so ambiguity can never
// lower the bar.
FMcpCapabilityDemand ResolveDemand(const FMcpPrequeueRequest& Request);

// Called from the response path. Refund hands back the single-use grant this
// request burned, for a request refused before any handler ran; Forget drops the
// record. Both are no-ops for a request that presented no nonce.
void RefundConsentForRequest(const FString& RequestId);
void ForgetConsentForRequest(const FString& RequestId);

// The handler for RequestId starts now (ProcessAutomationRequest): its grant stays spent whatever it answers. A
// failure is no proof of no effect (a batch delete that removed one actor and missed another answers DELETE_PARTIAL,
// and a file a handler wrote is in no journal), so only a refusal before this point is refunded, unless the handler
// itself vouches for having changed nothing.
void NoteDispatchStarted(const FString& RequestId);

// The handler of RequestId refused, and knows it changed nothing (it touched nothing yet, or put back all it touched):
// the grant its request burned is issued again, so a typo in a write does not cost a describe for a fresh one. Call it
// only from such a refusal; a request that succeeded keeps its grant spent whatever comes after. What it answers goes behind
// the refusal's message: that the grant still holds, nothing where none was sent. Untold, callers fetched a fresh one.
FString RefundUnchangedConsent(const FString& RequestId);

// Full gate in refusal order: scope, consent, project, path, console command,
// then quota. Quota is charged last so a request refused on authorization does
// not consume the principal's budget.
FMcpAuthorizationDecision Authorize(const FMcpPrequeueRequest& Request);

// A step a request runs in-process (system_control run_script): the same gate for the caller's principal, without
// consent, which the script's own grant covers for the capabilities it listed (the caller checks the list). Burns no
// nonce and records nothing, so RequestId stays empty.
FMcpAuthorizationDecision AuthorizeStep(const FMcpPrequeueRequest& Request);

// Asked as a call that waited for Play to end (options.afterPlay) starts, long after Authorize let it in: whether the
// token settings its caller came in under still stand, and whether another caller has leased what it names since. The
// rest was judged on the same caller and payload and still holds. A call with no principal on record is refused.
FMcpAuthorizationDecision StillAllowed(const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload);

// The principal Authorize allowed a request for, kept from the gate until the request ends (McpRequestPrincipals.cpp),
// so what the request runs, now or in a later continuation, is authorized for the same caller. Remember is false when
// MaxRemembered requests are open already: the call is refused, never another's entry dropped. Find is false for a
// request never authorized. Forget at every end: the reply, and any refusal or drop before a handler took it.
bool RememberRequestPrincipal(const FString& RequestId, const FMcpCapabilityPrincipal& Principal);
bool FindRequestPrincipal(const FString& RequestId, FMcpCapabilityPrincipal& OutPrincipal);

/** The content path prefixes that request's caller is held to; none for a caller held to no paths or none known. */
TArray<FString> RequestPathPrefixes(const FString& RequestId);
void ForgetRequestPrincipal(const FString& RequestId);
// How many requests hold a principal now (tests, and the busy refusal's message).
int32 RememberedRequestPrincipals();
// A step a request runs in-process under an id the server made (a script's step), remembered as Remember does and
// linked to that request: IsStepRequest is true while that request, not a later one under its id, is still open.
bool RememberStepPrincipal(const FString& StepId, const FString& ParentId, const FMcpCapabilityPrincipal& Principal);
bool IsStepRequest(const FString& RequestId, const FString& ParentId);
// Which request RequestId names now: the number its record got when it was remembered, 0 when none is on record. What
// is kept of a request elsewhere (McpWriteBarrier) is kept with it, so it never passes to a later request under that id.
uint64 RequestSerial(const FString& RequestId);
// RequestId was not given the level open in the editor or the editor's windows (McpWriteBarrier): kept on its record,
// and a step's on its request's while open, until the request ends. Read before the reply funnel forgets the request.
void MarkRequestWithheld(const FString& RequestId);
bool IsRequestWithheld(const FString& RequestId);

// The BOUNDED telemetry action class for a dispatch action, resolved
// from the same catalogue demand the gate uses, so "how dangerous was it" is
// reported by the authority rather than re-derived from the action string.
// Returns one of read/write/destructive/admin, or "unknown" when no catalogue
// record resolved. The capability id is read to decide resolved-vs-unresolved
// and is deliberately NOT returned: it must never become a metric label.
FString ResolveActionClass(const FString& DispatchAction, const TSharedPtr<FJsonObject>& Payload);

// The same gate for a request that reads project data without naming a
// capability — the native MCP primitives (resources/*, prompts/*, tools/list).
// The demand is a fixed `read` with no consent, because there is no catalogue
// record to resolve; every other check (project, path, quota) is identical.
FMcpAuthorizationDecision AuthorizeRead(const FMcpPrequeueRequest& Request);
} // namespace McpPrequeueGate
