#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpPrequeueCommands.h"
#include "Core/Swarm/McpLeases.h"

#include "Core/Security/McpConsentLedger.h"
#include "Core/Security/McpConsentWindows.h"
#include "EngineWireSettings.h"
#include "Foundation/McpPrincipalQuota.h"
#include "Misc/App.h"

// Demand resolution lives in the sibling McpPrequeueDemand.cpp and the console-command check in
// McpPrequeueCommands.cpp; this file owns the refusal ORDER.

namespace McpPrequeueGate
{
namespace
{
FMcpAuthorizationGrant ReadGrant(const TSharedPtr<FJsonObject>& Consent)
{
	FMcpAuthorizationGrant Grant;
	if (!Consent.IsValid()) return Grant;
	Grant.bConsentPresent = true;
	Consent->TryGetStringField(TEXT("capability"), Grant.ConsentCapability);
	Consent->TryGetStringField(TEXT("acknowledge"), Grant.ConsentAcknowledge);
	Consent->TryGetStringField(TEXT("nonce"), Grant.ConsentNonce);
	return Grant;
}

// RequestId -> the nonce that request burned. Bounded the same way the ledger
// is, so a long-lived editor never grows it without limit.
FCriticalSection& BurnMutex()
{
	static FCriticalSection Mutex;
	return Mutex;
}
TMap<FString, FString>& BurnedByRequest()
{
	static TMap<FString, FString> Map;
	return Map;
}
TArray<FString>& BurnOrder()
{
	static TArray<FString> Order;
	return Order;
}
void RememberBurnedNonce(const FString& RequestId, const FString& Nonce)
{
	if (RequestId.IsEmpty() || Nonce.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&BurnMutex());
	if (BurnOrder().Num() >= 4096)
	{
		BurnedByRequest().Remove(BurnOrder()[0]);
		BurnOrder().RemoveAt(0);
	}
	BurnOrder().Add(RequestId);
	BurnedByRequest().Add(RequestId, Nonce);
}
FString TakeBurnedNonce(const FString& RequestId)
{
	if (RequestId.IsEmpty())
	{
		return FString();
	}
	FScopeLock Lock(&BurnMutex());
	FString Nonce;
	if (BurnedByRequest().RemoveAndCopyValue(RequestId, Nonce))
	{
		BurnOrder().RemoveSingle(RequestId);
	}
	return Nonce;
}

// Another agent's lease on what this write names (Core/Swarm/McpLeases.h); reads and the lease call itself pass.
FMcpAuthorizationDecision CheckLease(
	const FMcpCapabilityPrincipal& Principal, const FMcpCapabilityDemand& Demand, const TSharedPtr<FJsonObject>& Payload)
{
	const FString Leased = Demand.RequiredScope == EMcpCapabilityScope::Read || Demand.CapabilityId == TEXT("system_control.lease") ? FString() : McpLeases::Refusal(Principal, Payload);
	if (Leased.IsEmpty())
	{
		return FMcpAuthorizationDecision::Allow();
	}
	FMcpAuthorizationDecision Decision = FMcpAuthorizationDecision::Deny(TEXT("LEASE_HELD"), Leased);
	Decision.bRetryable = true;
	return Decision;
}

FMcpAuthorizationDecision AuthorizeWithDemand(
	const FMcpPrequeueRequest& Request, const FMcpCapabilityDemand& Demand)
{
	const FMcpCapabilityPrincipal& Principal = *Request.Principal;

	FMcpAuthorizationDecision Decision =
		McpCapabilityAuthorization::CheckScope(Principal, Demand);
	if (!Decision.bAllowed) return Decision;

	// Before consent, so a caller held to paths is never asked to consent to what it may not run.
	Decision = McpCapabilityAuthorization::CheckHeldCallers(Principal, Demand);
	if (!Decision.bAllowed) return Decision;

	const FMcpAuthorizationGrant Grant = ReadGrant(Request.Consent);
	// A consent window the user opened stands in for an explicit-consent call's grant (McpConsentWindows.h).
	const FMcpConsentWindowUse Window = Grant.bConsentPresent ? FMcpConsentWindowUse()
		: FMcpConsentWindows::Get().TakeFor(Principal, Demand, Request.Payload, Request.bRequireIssuedNonce);
	Decision = Window.Id.IsEmpty() ? McpCapabilityAuthorization::CheckConsent(Demand, Grant) : FMcpAuthorizationDecision::Allow();
	if (!Decision.bAllowed) return Decision;

	Decision = McpCapabilityAuthorization::CheckProject(Principal, FApp::GetProjectName());
	if (!Decision.bAllowed) return Decision;

	// Strict collection for a path-restricted principal only, so an unrestricted
	// principal keeps its previous behaviour exactly.
	const FMcpPayloadPathScan Scan = McpCapabilityAuthorization::CollectPayloadPaths(
		Request.Payload, Principal.IsPathRestricted());

	Decision = McpCapabilityAuthorization::CheckPaths(Principal, Scan.Paths);
	if (!Decision.bAllowed) return Decision;

	// Every path the scan DID collect is in-prefix. Coverage asks the second,
	// harder question: was the scan complete, and did it see a target at all?
	Decision = McpCapabilityAuthorization::CheckPathCoverage(Principal, Demand, Scan);
	if (!Decision.bAllowed) return Decision;

	Decision = CheckConsoleCommands(Request.Payload);
	if (!Decision.bAllowed) return Decision;

	Decision = CheckLease(Principal, Demand, Request.Payload);
	if (!Decision.bAllowed) return Decision;

	// Single-use grants burn here, AFTER every authorization refusal and BEFORE
	// the quota charge. Two consequences are deliberate: a replay is rejected
	// before it can spend the principal's budget, and a quota-exceeded call has
	// already consumed its grant, so it needs a fresh one (re-run describe) once
	// the window rolls. On native /mcp the nonce must be one describe (or the
	// consent ask) minted for this capability; a made-up nonce was taken as fresh
	// and a missing one as legacy. The WebSocket door skips a grant without one.
	// A call that asks for none neither spends the grant sent with it nor is refused over it: describe hands one out for
	// what a parameter raises (run_script's destructive), and callers pass it back with calls that do not send that one.
	const bool bAsks = !Demand.ConsentMode.IsEmpty() && !Demand.ConsentMode.Equals(TEXT("none"), ESearchCase::IgnoreCase);
	if (bAsks && Grant.bConsentPresent && (Request.bRequireIssuedNonce || !Grant.ConsentNonce.IsEmpty()))
	{
		const EMcpConsentNonce Nonce = FMcpConsentLedger::Get().Consume(
			Grant.ConsentNonce, Demand.CapabilityId, Request.bRequireIssuedNonce);
		if (Nonce == EMcpConsentNonce::Reused)
		{
			return FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::ConsentReused,
				TEXT("This consent grant was already used by an earlier call. Consent grants are single-use: re-run describe for a fresh grant and retry."));
		}
		if (Nonce == EMcpConsentNonce::NotIssued)
		{
			FMcpAuthorizationDecision NotIssued = FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::ConsentNotIssued,
				FString::Printf(TEXT("This consent grant's nonce was not minted by describe for '%s'. %s Run describe for the capability "
					"(with param, the reply is small) and send its consentGrant back unchanged, nonce included."),
					*Demand.CapabilityId, *FMcpConsentLedger::Get().WhyNotIssued(Grant.ConsentNonce, Demand.CapabilityId)));
			NotIssued.ConsentScope = Demand.ConsentMode;
			return NotIssued;
		}
		// Remember what this request burned, so a request refused before its
		// handler runs (a requirement not met, a dialog in the way) gets it back.
		// NoteDispatchStarted moves the record aside once the handler starts.
		RememberBurnedNonce(Request.RequestId, Grant.ConsentNonce);
	}

	FString QuotaReason;
	if (!FMcpPrincipalQuotaLedger::Get().TryCharge(Principal, Request.bIsToolCall, QuotaReason))
	{
		FMcpAuthorizationDecision Quota =
			FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::QuotaExceeded, QuotaReason);
		// The only policy refusal that succeeds on a later retry, once the
		// principal's window rolls; every other refusal is permanent as configured.
		Quota.bRetryable = true;
		return Quota;
	}
	if (!RememberRequestPrincipal(Request.RequestId, Principal))
	{
		FMcpAuthorizationDecision Busy = FMcpAuthorizationDecision::Deny(TEXT("AUTOMATION_QUEUE_FULL"), FString::Printf(
			TEXT("%d calls are still open in the editor; this one was not started. Send it again once some have answered."),
			RememberedRequestPrincipals()));
		Busy.bRetryable = true;
		return Busy;
	}
	return FMcpAuthorizationDecision::Allow(Window.Id, Window.UsesLeft);
}

FMcpAuthorizationDecision RequirePrincipal(const FMcpPrequeueRequest& Request)
{
	if (Request.Principal)
	{
		return FMcpAuthorizationDecision::Allow();
	}
	return FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::ScopeNotGranted,
		TEXT("No capability principal is bound to this connection."));
}
} // namespace

void NoteDispatchStarted(const FString& RequestId)
{
	// A handler can write a file, run a script or delete what no journal records, so a failed reply is no proof that
	// nothing happened: from here the grant stays spent, whatever the request answers, unless the handler vouches for
	// having changed nothing (RefundUnchangedConsent). The record moves aside, out of the reply funnel's reach.
	RememberBurnedNonce(TEXT("dispatched:") + RequestId, TakeBurnedNonce(RequestId));
}

FString RefundUnchangedConsent(const FString& RequestId)
{
	const FString Nonce = TakeBurnedNonce(TEXT("dispatched:") + RequestId);
	FMcpConsentLedger::Get().Refund(Nonce);
	return Nonce.IsEmpty() ? FString() : FString(TEXT(" The consent grant you sent still holds: send it again with the next try."));
}

void RefundConsentForRequest(const FString& RequestId)
{
	// Only a request no handler ran still has its burn record.
	FMcpConsentLedger::Get().Refund(TakeBurnedNonce(RequestId));
}

void ForgetConsentForRequest(const FString& RequestId)
{
	TakeBurnedNonce(RequestId);
	TakeBurnedNonce(TEXT("dispatched:") + RequestId); // a success: nothing after it may hand the grant back
}

FMcpAuthorizationDecision Authorize(const FMcpPrequeueRequest& Request)
{
	const FMcpAuthorizationDecision Bound = RequirePrincipal(Request);
	if (!Bound.bAllowed) return Bound;
	return AuthorizeWithDemand(Request, ResolveDemand(Request));
}

FMcpAuthorizationDecision AuthorizeStep(const FMcpPrequeueRequest& Request)
{
	const FMcpAuthorizationDecision Bound = RequirePrincipal(Request);
	if (!Bound.bAllowed) return Bound;
	FMcpCapabilityDemand Demand = ResolveDemand(Request);
	Demand.ConsentMode = TEXT("none");
	return AuthorizeWithDemand(Request, Demand);
}

FMcpAuthorizationDecision StillAllowed(const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload)
{
	FMcpCapabilityPrincipal Principal;
	if (!FindRequestPrincipal(RequestId, Principal) ||
		Principal.AuthorityRevision != McpCapabilityPrincipal::AuthorityRevision(*GetDefault<UEngineWireSettings>()))
	{
		return FMcpAuthorizationDecision::Deny(TEXT("REAUTHENTICATION_REQUIRED"),
			TEXT("The editor's access settings were changed while this call waited for Play to end: nothing ran. Send it again."));
	}
	FMcpPrequeueRequest Request;
	Request.Principal = &Principal;
	Request.DispatchAction = Action;
	Request.Payload = Payload;
	return CheckLease(Principal, ResolveDemand(Request), Payload);
}

FMcpAuthorizationDecision AuthorizeRead(const FMcpPrequeueRequest& Request)
{
	const FMcpAuthorizationDecision Bound = RequirePrincipal(Request);
	if (!Bound.bAllowed) return Bound;

	FMcpCapabilityDemand Demand;
	Demand.RequiredScope = EMcpCapabilityScope::Read;
	Demand.ConsentMode = TEXT("none");
	return AuthorizeWithDemand(Request, Demand);
}
} // namespace McpPrequeueGate
