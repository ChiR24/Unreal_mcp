#include "Foundation/McpCapabilityAuthorization.h"

namespace McpAuthorizationCodes
{
const TCHAR* const ScopeNotGranted = TEXT("SCOPE_NOT_GRANTED");
const TCHAR* const ConsentRequired = TEXT("CONSENT_REQUIRED");
const TCHAR* const ConsentReused = TEXT("CONSENT_REUSED");
const TCHAR* const ConsentNotIssued = TEXT("CONSENT_NOT_ISSUED");
const TCHAR* const PathNotPermitted = TEXT("PATH_NOT_PERMITTED");
const TCHAR* const ProjectNotPermitted = TEXT("PROJECT_NOT_PERMITTED");
const TCHAR* const QuotaExceeded = TEXT("QUOTA_EXCEEDED");
const TCHAR* const CommandBlocked = TEXT("COMMAND_BLOCKED");
} // namespace McpAuthorizationCodes

FMcpAuthorizationDecision FMcpAuthorizationDecision::Allow(const FString& InConsentWindow, int32 InUsesLeft)
{
	FMcpAuthorizationDecision Decision;
	Decision.ConsentWindow = InConsentWindow;
	Decision.ConsentWindowUsesLeft = InUsesLeft;
	return Decision;
}

FMcpAuthorizationDecision FMcpAuthorizationDecision::Deny(const TCHAR* Code, const FString& InMessage)
{
	FMcpAuthorizationDecision Decision;
	Decision.bAllowed = false;
	Decision.ErrorCode = Code;
	Decision.Message = InMessage;
	return Decision;
}

namespace McpCapabilityAuthorization
{
namespace
{
// Normalize for comparison only: trailing slashes are insignificant.
FString NormalizeForContainment(const FString& Value)
{
	FString Normalized = Value;
	while (Normalized.EndsWith(TEXT("/")) && Normalized.Len() > 1)
	{
		Normalized.LeftChopInline(1);
	}
	return Normalized;
}
} // namespace

FMcpAuthorizationDecision CheckScope(
	const FMcpCapabilityPrincipal& Principal, const FMcpCapabilityDemand& Demand)
{
	// RequiredScope, then each scope a sent parameter added; the first one missing is the one named.
	EMcpCapabilityScope Missing = Demand.RequiredScope;
	bool bAllowed = Principal.IsScopeAuthorized(Missing);
	for (const EMcpCapabilityScope Also : Demand.AlsoRequiredScopes)
	{
		if (bAllowed && !Principal.IsScopeAuthorized(Also))
		{
			bAllowed = false;
			Missing = Also;
		}
	}
	if (bAllowed)
	{
		return FMcpAuthorizationDecision::Allow();
	}
	TArray<FString> Granted;
	for (const EMcpCapabilityScope Scope : Principal.Scopes)
	{
		Granted.Add(McpCapabilityPrincipal::ScopeToString(Scope));
	}
	FMcpAuthorizationDecision Decision = FMcpAuthorizationDecision::Deny(
		McpAuthorizationCodes::ScopeNotGranted,
		FString::Printf(
			TEXT("Scope '%s' is required for '%s'; this principal holds [%s]."),
			*McpCapabilityPrincipal::ScopeToString(Missing),
			Demand.CapabilityId.IsEmpty() ? TEXT("this action") : *Demand.CapabilityId,
			Granted.Num() > 0 ? *FString::Join(Granted, TEXT(",")) : TEXT("none")));
	Decision.RequiredScope = McpCapabilityPrincipal::ScopeToString(Missing);
	Decision.GrantedScopes = MoveTemp(Granted);
	return Decision;
}

FMcpAuthorizationDecision CheckConsent(
	const FMcpCapabilityDemand& Demand, const FMcpAuthorizationGrant& Grant)
{
	const FString Mode = Demand.ConsentMode.IsEmpty() ? TEXT("none") : Demand.ConsentMode.ToLower();
	if (Mode == TEXT("none"))
	{
		return FMcpAuthorizationDecision::Allow();
	}

	// Say what would satisfy this, not just that it was refused. The message
	// used to name the gap and point at describe, so a caller's first use of any
	// consent-bearing capability cost a whole contract dump to learn two strings
	// this function already holds. The grant is not a secret -- describe hands it
	// to anyone who asks -- and the re-send still names the capability itself,
	// which is the entire point of the gate.
	auto Refuse = [&Demand, &Mode]()
	{
		const bool bKnown = !Demand.CapabilityId.IsEmpty();
		FString Message = FString::Printf(
			TEXT("Capability '%s' requires '%s' consent naming that exact capability."),
			bKnown ? *Demand.CapabilityId : TEXT("this action"), *Mode);
		if (bKnown)
		{
			// A consent a parameter raised is minted by describing that parameter: a plain describe gives none.
			const FString Describe = Demand.ConsentRaisedBy.IsEmpty() ? FString::Printf(TEXT("'%s'"), *Demand.CapabilityId)
				: FString::Printf(TEXT("'%s' with param %s (sending %s raises its consent)"), *Demand.CapabilityId, *Demand.ConsentRaisedBy, *Demand.ConsentRaisedBy);
			Message += FString::Printf(
				TEXT(" Run describe for %s and re-send this same call with its consentGrant ")
				TEXT("({\"capability\":\"%s\",\"acknowledge\":\"%s\",\"nonce\":...}, the nonce single-use) ")
				TEXT("as the top-level consent sibling of params, not inside params."),
				*Describe, *Demand.CapabilityId, *Mode);
		}
		FMcpAuthorizationDecision Decision = FMcpAuthorizationDecision::Deny(
			McpAuthorizationCodes::ConsentRequired, Message);
		Decision.ConsentScope = Mode;
		return Decision;
	};

	// A grant authorizes only the capability it names. Consent is never inferred
	// from loopback, a prior call, idempotency or preview.
	if (!Grant.bConsentPresent || !Demand.AcceptsConsentName(Grant.ConsentCapability) ||
		Demand.CapabilityId.IsEmpty())
	{
		return Refuse();
	}

	const FString Acknowledge = Grant.ConsentAcknowledge.ToLower();
	if (Mode == TEXT("elevated"))
	{
		return Acknowledge == TEXT("elevated") ? FMcpAuthorizationDecision::Allow() : Refuse();
	}
	// "explicit" is satisfied by an explicit or a stronger elevated acknowledgement.
	const bool bSatisfied = Acknowledge == TEXT("explicit") || Acknowledge == TEXT("elevated");
	return bSatisfied ? FMcpAuthorizationDecision::Allow() : Refuse();
}

bool IsPathWithinPrefix(const FString& Path, const FString& Prefix)
{
	const FString NormalizedPath = NormalizeForContainment(Path);
	const FString NormalizedPrefix = NormalizeForContainment(Prefix);
	if (NormalizedPrefix.IsEmpty())
	{
		return false;
	}
	if (NormalizedPath.Equals(NormalizedPrefix, ESearchCase::IgnoreCase))
	{
		return true;
	}
	// Boundary-aware: only a real path separator may follow the prefix, so
	// "/Game/Team" never admits "/Game/TeamOther".
	return NormalizedPath.StartsWith(NormalizedPrefix + TEXT("/"), ESearchCase::IgnoreCase);
}

FMcpAuthorizationDecision CheckPaths(
	const FMcpCapabilityPrincipal& Principal, const TArray<FString>& Paths)
{
	if (!Principal.IsPathRestricted())
	{
		return FMcpAuthorizationDecision::Allow();
	}
	for (const FString& Path : Paths)
	{
		// Collection hands back a canonical path for everything it could trust.
		// A residual traversal, colon or backslash therefore means the value had
		// no trustworthy canonical form — and prefix matching would MISREAD it:
		// "/Game/TeamA/../TeamB" starts with "/Game/TeamA/" yet resolves outside.
		if (Path.Contains(TEXT("..")) || Path.Contains(TEXT(":")) || Path.Contains(TEXT("\\")))
		{
			return FMcpAuthorizationDecision::Deny(
				McpAuthorizationCodes::PathNotPermitted,
				TEXT("A path in this request is not in canonical form and was refused."));
		}
		// Collection carries a relative path-parameter value raw: handlers root it differently, so it names no
		// one package this check could hold to a prefix.
		if (!Path.StartsWith(TEXT("/")))
		{
			return FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::PathNotPermitted, FString::Printf(
				TEXT("Path '%s' is relative; a path-restricted principal names each path in full (/Game/...)."), *Path));
		}
		bool bPermitted = false;
		for (const FString& Prefix : Principal.AllowedPathPrefixes)
		{
			if (IsPathWithinPrefix(Path, Prefix))
			{
				bPermitted = true;
				break;
			}
		}
		if (!bPermitted)
		{
			return FMcpAuthorizationDecision::Deny(
				McpAuthorizationCodes::PathNotPermitted,
				FString::Printf(
					TEXT("Path '%s' is outside the allowed prefixes for this principal."), *Path));
		}
	}
	return FMcpAuthorizationDecision::Allow();
}

FMcpAuthorizationDecision CheckPathCoverage(
	const FMcpCapabilityPrincipal& Principal,
	const FMcpCapabilityDemand& Demand,
	const FMcpPayloadPathScan& Scan)
{
	if (!Principal.IsPathRestricted())
	{
		return FMcpAuthorizationDecision::Allow();
	}
	// An incomplete scan is not evidence of absence. Padding the payload past the
	// node budget, or nesting the real path below the depth limit, would
	// otherwise collect nothing and be admitted.
	if (Scan.bTruncated)
	{
		return FMcpAuthorizationDecision::Deny(
			McpAuthorizationCodes::PathNotPermitted,
			TEXT("This payload is too large or too deeply nested for path confinement to "
				 "verify completely, so it was refused. Send fewer values or flatten it."));
	}
	const auto Mutates = [](EMcpCapabilityScope Scope)
	{
		return Scope == EMcpCapabilityScope::Write || Scope == EMcpCapabilityScope::Destructive;
	};
	const bool bMutating = Mutates(Demand.RequiredScope) || Demand.AlsoRequiredScopes.ContainsByPredicate(Mutates);
	// A path the dispatched action never reads (a folded family's other variant's parameter, a key no record declares)
	// is checked like the rest, but shows nothing of where the action writes.
	const bool bTargetRead = !Demand.bTargetParamsKnown ? Scan.Targets > 0
		: Scan.TargetKeys.ContainsByPredicate([&Demand](const FString& Key)
		{
			return Demand.TargetParams.ContainsByPredicate([&Key](const FString& Param) { return Param.Equals(Key, ESearchCase::IgnoreCase); });
		});
	if (!bMutating || !Demand.bDeclaresPathParameter || bTargetRead)
	{
		return FMcpAuthorizationDecision::Allow();
	}
	// Nothing was collected that the action reads, yet it declares somewhere to
	// write. The target therefore comes from a server-side default, from a
	// folder/name join the scan cannot see, or from the open editor world — none
	// of which confinement can prove is inside a prefix.
	return FMcpAuthorizationDecision::Deny(
		McpAuthorizationCodes::PathNotPermitted,
		FString(TEXT("This capability writes to a path parameter that the request did not supply, "
			 "so its target cannot be proven inside the allowed prefixes for this "
			 "principal. Supply the path parameter explicitly.")) +
		(Scan.Targets > 0 ? TEXT(" A path sent under a parameter this action does not read shows nothing of where it writes.") : TEXT("")));
}

FMcpAuthorizationDecision CheckHeldCallers(
	const FMcpCapabilityPrincipal& Principal, const FMcpCapabilityDemand& Demand)
{
	if (!Principal.IsPathRestricted() || Demand.HeldRefusedBy.IsEmpty())
	{
		return FMcpAuthorizationDecision::Allow();
	}
	return FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::PathNotPermitted, FString::Printf(
		TEXT("%s acts on the whole editor or project, not on content inside the paths this principal is held to, so "
			 "it is not permitted to this principal. A caller not held to paths can run it."),
		*Demand.HeldRefusedBy));
}

FMcpAuthorizationDecision CheckProject(
	const FMcpCapabilityPrincipal& Principal, const FString& ProjectName)
{
	if (!Principal.IsProjectRestricted())
	{
		return FMcpAuthorizationDecision::Allow();
	}
	for (const FString& Allowed : Principal.AllowedProjects)
	{
		if (Allowed.Equals(ProjectName, ESearchCase::IgnoreCase))
		{
			return FMcpAuthorizationDecision::Allow();
		}
	}
	return FMcpAuthorizationDecision::Deny(
		McpAuthorizationCodes::ProjectNotPermitted,
		FString::Printf(TEXT("Project '%s' is not in the allowed project list for this principal."),
			*ProjectName));
}

} // namespace McpCapabilityAuthorization
