#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#include "Foundation/McpCapabilityPrincipal.h"

// Pure authorization predicates shared by BOTH transports (the WebSocket
// bridge and native /mcp). Everything here is side-effect free and depends only
// on Foundation, so the same decision is reproducible in an automation test with
// no editor, socket or session. Composition with the capability catalogue, the
// console-command policy and the quota ledger happens one layer up in
// Core/Security/McpPrequeueGate.h; this header never reaches into Domains or MCP.

// What a capability demands of its caller. The defaults are FAIL-CLOSED: an
// action that is not in the canonical catalogue demands Admin, so a raw
// WebSocket client naming an unknown action is refused unless it holds Admin.
struct FMcpCapabilityDemand
{
	EMcpCapabilityScope RequiredScope = EMcpCapabilityScope::Admin;
	// Scopes a parameter the call sent adds (policy.raisedBy), needed AS WELL as RequiredScope: membership is
	// exact-set, so swapping read for write would let a write-only token read.
	TArray<EMcpCapabilityScope> AlsoRequiredScopes;
	// "none" | "explicit" | "elevated", the CONSENT_MODES of the capability records.
	FString ConsentMode = TEXT("none");
	// The parameter the call sent that raised ConsentMode above the record's own (policy.consentRaisedBy); empty if none.
	FString ConsentRaisedBy;
	FString CapabilityId;
	// Every other name a grant may use for this capability: its declared aliases
	// and its {tool}.{action} legacy pairs (a folded family's old names included).
	TArray<FString> ConsentNames;

	// Case-sensitive: FString::operator== and TArray::Contains compare IgnoreCase,
	// too loose for an authorization predicate.
	bool AcceptsConsentName(const FString& Name) const
	{
		if (Name.IsEmpty())
		{
			return false;
		}
		if (Name.Equals(CapabilityId, ESearchCase::CaseSensitive))
		{
			return true;
		}
		return ConsentNames.ContainsByPredicate(
			[&Name](const FString& Candidate)
			{
				return Candidate.Equals(Name, ESearchCase::CaseSensitive);
			});
	}

	// True when the resolved capability DECLARES a path-bearing parameter, so a
	// caller who omits it gets a SERVER-SIDE default folder the payload never
	// mentions. Defaults true: an unresolved capability fails closed.
	bool bDeclaresPathParameter = true;

	// The top-level parameters the dispatched action reads (Core/Security/Records/McpPrequeueRecordPolicy.h,
	// DispatchedParams): only an in-prefix target under one of them shows where it writes. A path under a key it never
	// reads (one a folded family's other variant declares, or one no record declares, which the bridge passes on) shows
	// nothing. With bTargetParamsKnown false, a target under any key counts.
	TArray<FString> TargetParams;
	bool bTargetParamsKnown = false;

	// What refuses the call to a caller held to content paths (policy.heldCallers): the capability id, "<id> action
	// <name>" or "<id> with <param>"; empty when nothing does (Core/Security/Records/McpPrequeueRecordPolicy.h). An
	// unresolved capability leaves it empty: it demands Admin, which no caller held to paths holds.
	FString HeldRefusedBy;
};

// What the caller presented. Consent arrives as an automation_request envelope
// sibling (never a handler param) and is re-validated here. The plugin never
// infers consent from loopback, a prior call, idempotency or preview.
struct FMcpAuthorizationGrant
{
	FString ConsentCapability;
	FString ConsentAcknowledge;
	// Per-describe nonce issued alongside the grant. Grants without one (older
	// clients) keep the previous capability-match-only
	// behaviour; grants carrying one are single-use and burn on first acceptance.
	FString ConsentNonce;
	bool bConsentPresent = false;
};

// Stable machine-readable refusal codes.
namespace McpAuthorizationCodes
{
extern const TCHAR* const ScopeNotGranted;
extern const TCHAR* const ConsentRequired;
extern const TCHAR* const ConsentReused;
extern const TCHAR* const ConsentNotIssued;
extern const TCHAR* const PathNotPermitted;
extern const TCHAR* const ProjectNotPermitted;
extern const TCHAR* const QuotaExceeded;
extern const TCHAR* const CommandBlocked;
} // namespace McpAuthorizationCodes

struct FMcpAuthorizationDecision
{
	bool bAllowed = true;
	FString ErrorCode;
	FString Message;

	// Typed-error payload:
	// authorization/SCOPE_NOT_GRANTED carries requiredScope + grantedScopes,
	// consent/CONSENT_REQUIRED carries scope, quota/QUOTA_EXCEEDED carries
	// retryable. Carried on the decision so BOTH transports build the identical
	// typed error from one source instead of each re-deriving it.
	FString RequiredScope;
	TArray<FString> GrantedScopes;
	FString ConsentScope;
	bool bRetryable = false;

	// Set when a consent window the user opened stood in for this call's grant (Core/Security/McpConsentWindows.h).
	FString ConsentWindow;
	int32 ConsentWindowUsesLeft = 0;

	static FMcpAuthorizationDecision Allow(const FString& InConsentWindow = FString(), int32 InUsesLeft = 0);
	static FMcpAuthorizationDecision Deny(const TCHAR* Code, const FString& InMessage);
};

// One bounded payload scan. bTruncated is the honest answer to "did the scan
// reach every value?" — when it is true the collected list proves NOTHING about
// what the scan never visited, so a hostile client cannot pad a payload past the
// node budget or nest below the depth limit and have its real path go uncollected.
struct FMcpPayloadPathScan
{
	TArray<FString> Paths;
	// How many of Paths a value named as a whole (a path, export text, a relative value under a path key). The rest are
	// paths written inside a longer value (a type spec, a list, a command, prose): checked like the others, but not
	// targets, so they never count as the in-prefix target path coverage asks for.
	int32 Targets = 0;
	// The payload's top-level keys a target was found under (in the key's value, or the key itself): coverage counts a
	// target only under a parameter the dispatched action reads (FMcpCapabilityDemand::TargetParams).
	TArray<FString> TargetKeys;
	bool bTruncated = false;
};

// The JSON values a pre-queue scan (paths, console commands) visits before it stops and refuses the payload as
// unchecked. It has to cover the largest payload a schema allows: at 4096, a 392-item spawn batch with transforms
// (about 16 values an item) was refused although batches declare up to 500 items. Walking them costs the same order
// as the parse that built them.
inline constexpr int32 McpMaxPayloadScanNodes = 262144;
// The nesting depth those scans and execute's string-length walk go to: a hostile client cannot make the gate walk an
// unbounded structure before its request is even queued, and no payload nested deeper reaches the queue.
inline constexpr int32 McpMaxPayloadScanDepth = 24;

namespace McpCapabilityAuthorization
{
// Exact-set scope membership with an Admin wildcard, refused with the caller-safe
// required/granted summary. Never emits the presented token.
FMcpAuthorizationDecision CheckScope(
	const FMcpCapabilityPrincipal& Principal, const FMcpCapabilityDemand& Demand);

// "none" passes without a grant; "explicit" accepts explicit|elevated; "elevated"
// accepts only elevated. A grant is honoured only when it names THIS capability,
// so consent for one capability can never authorize another.
FMcpAuthorizationDecision CheckConsent(
	const FMcpCapabilityDemand& Demand, const FMcpAuthorizationGrant& Grant);

// The single-use consent nonce ledger is Core/Security/McpConsentLedger.h.

// Boundary-aware containment: the prefix "/Game/Team" permits "/Game/Team" and
// "/Game/Team/Sub" but never "/Game/TeamOther".
bool IsPathWithinPrefix(const FString& Path, const FString& Prefix);

// An unrestricted principal passes. A restricted principal must have EVERY
// candidate path inside at least one allowed prefix; a request that carries no
// path passes.
FMcpAuthorizationDecision CheckPaths(
	const FMcpCapabilityPrincipal& Principal, const TArray<FString>& Paths);

FMcpAuthorizationDecision CheckProject(
	const FMcpCapabilityPrincipal& Principal, const FString& ProjectName);

// Every UE-rooted path anywhere in the payload, CANONICALIZED first (separator,
// `/Content` alias, bare-relative rooting) so the gate sees the same string the
// handler will resolve. Values are scanned rather than read from an allowlist of
// key names, so an unusual key cannot smuggle a path past the gate. Recursion
// depth and visited-node count are bounded.
//
// bStrict is set for a path-RESTRICTED principal only. It widens collection to
// bare-relative values under path parameters and to values whose canonical form
// was refused, so such a request fails closed instead of collecting nothing and
// being admitted. An unrestricted principal is unaffected.
FMcpPayloadPathScan CollectPayloadPaths(const TSharedPtr<FJsonObject>& Payload, bool bStrict = false);

// True for a parameter name a handler roots at `/Game` even with no separator,
// so `packagePath: "Secret"` becomes `/Game/Secret`. Shared by payload
// collection and by capability-record inspection so "is this a path parameter?"
// has exactly ONE answer on both sides of the gate.
bool IsPathParameterKey(const FString& Key);

// The rule that closes the escapes value scanning structurally CANNOT see: a
// folder/name join where only the folder was checked, an optional path
// parameter left out so a server-side default applies, and a bare-relative
// value under a key no allowlist names. For a path-RESTRICTED principal running
// a project-MUTATING capability whose dispatched action DECLARES a path parameter,
// the request must carry at least one provable in-prefix target under a parameter
// that action reads — and the scan that looked for it must have run to completion.
FMcpAuthorizationDecision CheckPathCoverage(
	const FMcpCapabilityPrincipal& Principal,
	const FMcpCapabilityDemand& Demand,
	const FMcpPayloadPathScan& Scan);

// What a capability changes beside content has no path for CheckPaths and CheckPathCoverage to hold: settings and
// config the project keeps, plugins, code, tests, builds, the editor itself, files and records every caller shares. A
// path-restricted principal is refused a call its demand marks (HeldRefusedBy) with PATH_NOT_PERMITTED; an
// unrestricted one passes.
FMcpAuthorizationDecision CheckHeldCallers(
	const FMcpCapabilityPrincipal& Principal, const FMcpCapabilityDemand& Demand);
} // namespace McpCapabilityAuthorization
