#include "Core/Security/McpPrequeueGate.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"

// Capability-demand resolution for the pre-queue gate.
//
// Split out of McpPrequeueGate.cpp so both stay under the plugin's 250 pure-line
// ceiling. The security property this file owns: THE GATE AND THE DISPATCHER
// MUST RESOLVE THE SAME ACTION.
//
// It does that by construction rather than by agreement — it calls the very
// function the dispatch macros call, McpHandlerUtils::NormalizeAction, which
// reads `payload.subAction` and otherwise falls back to the envelope action.
// It deliberately does NOT read `payload.action`, so a decoy value there can
// never lower the demand below what NormalizeAction resolves.
//
// That is only half the property, because `payload.action` is NOT an unread
// field: roughly ten domain dispatchers (system_control, control_actor,
// control_editor, manage_level, environment, animation, manage_input, effect,
// blueprint) resolve their sub-action from it. Reading it here would let a
// client lower its own scope; ignoring it while a dispatcher honours it would
// let a client RAISE what runs past what was authorized. Neither is acceptable,
// so the other half is enforced before this runs:
// FMcpConnectionManager::AuthorizeAutomationRequest NORMALIZES any
// automation_request whose payload declares both fields with different values
// (overwriting `action` from the authoritative `subAction`), and
// McpNativeTransportGatewayExecute stamps `subAction`
// unconditionally from the server-resolved action. By the time a payload reaches
// this function the two fields cannot disagree — do not remove either guard
// without making every dispatcher call NormalizeAction.

namespace McpPrequeueGate
{
namespace
{
int32 ScopeStrictness(EMcpCapabilityScope Scope)
{
	switch (Scope)
	{
	case EMcpCapabilityScope::Read:
		return 0;
	case EMcpCapabilityScope::Write:
		return 1;
	case EMcpCapabilityScope::Destructive:
		return 2;
	case EMcpCapabilityScope::Admin:
		return 3;
	}
	return 3;
}

// An unrecognised scope string is treated as Admin, so a catalogue that ever
// grows a new scope name cannot silently downgrade a demand.
EMcpCapabilityScope ScopeFromString(const FString& Value)
{
	const FString Lower = Value.ToLower();
	if (Lower == TEXT("read")) return EMcpCapabilityScope::Read;
	if (Lower == TEXT("write")) return EMcpCapabilityScope::Write;
	if (Lower == TEXT("destructive")) return EMcpCapabilityScope::Destructive;
	return EMcpCapabilityScope::Admin;
}

int32 ConsentStrictness(const FString& Mode)
{
	const FString Lower = Mode.ToLower();
	if (Lower == TEXT("elevated")) return 2;
	if (Lower == TEXT("explicit")) return 1;
	return 0;
}

void ReadPolicy(const FMcpCapabilityRecord& Record, EMcpCapabilityScope& OutScope, FString& OutConsent)
{
	OutScope = EMcpCapabilityScope::Admin;
	OutConsent = TEXT("none");
	if (!Record.Policy.IsValid())
	{
		return;
	}
	FString ScopeText;
	if (Record.Policy->TryGetStringField(TEXT("requiredScope"), ScopeText))
	{
		OutScope = ScopeFromString(ScopeText);
	}
	FString ConsentText;
	if (Record.Policy->TryGetStringField(TEXT("consent"), ConsentText))
	{
		OutConsent = ConsentText;
	}
}

// A parameter sent as nothing asks for nothing: false (replace false removes no node), null, or an empty list or object
// (save_recipe's destructive [] lists no step). Any other value asks, a string or a number included, so "false" does.
bool AsksFor(const TSharedPtr<FJsonValue>& Sent)
{
	return Sent.IsValid() && Sent->Type != EJson::Null && !(Sent->Type == EJson::Boolean && !Sent->AsBool()) &&
		!(Sent->Type == EJson::Array && Sent->AsArray().Num() == 0) && !(Sent->Type == EJson::Object && Sent->AsObject()->Values.Num() == 0);
}

// A parameter the record lists under policy.raisedBy turns the call into more than its own scope: sample_motion
// watches (read), but its inputs press keys in the game, and Escape stops Play. Sending one that asks for something
// (AsksFor) demands that scope as well as the record's own (CheckScope needs every one).
void RaiseForPayload(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Payload,
                     TArray<EMcpCapabilityScope>& OutAlsoRequired)
{
	const TSharedPtr<FJsonObject>* RaisedBy = nullptr;
	if (!Payload.IsValid() || !Record.Policy.IsValid() ||
		!Record.Policy->TryGetObjectField(TEXT("raisedBy"), RaisedBy) || !RaisedBy)
	{
		return;
	}
	for (const auto& Pair : (*RaisedBy)->Values)
	{
		if (!AsksFor(Payload->TryGetField(FString(*Pair.Key)))) continue;
		// An unreadable entry demands Admin, as an unknown scope string does.
		FString ScopeText;
		OutAlsoRequired.AddUnique(Pair.Value.IsValid() && Pair.Value->TryGetString(ScopeText)
			? ScopeFromString(ScopeText)
			: EMcpCapabilityScope::Admin);
	}
}

// A parameter the record lists under policy.consentRaisedBy raises the consent the call needs: sample_motion's calls
// run functions as call_actor_function does, so they need its elevated grant. An entry that is no mode demands elevated.
// A parameter sent as nothing (AsksFor) raises nothing.
void RaiseConsentForPayload(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Payload, FString& InOutConsent,
                            FString& OutRaisedBy)
{
	const TSharedPtr<FJsonObject>* RaisedBy = nullptr;
	if (!Payload.IsValid() || !Record.Policy.IsValid() || !Record.Policy->TryGetObjectField(TEXT("consentRaisedBy"), RaisedBy) || !RaisedBy) return;
	for (const auto& Pair : (*RaisedBy)->Values)
	{
		FString Mode;
		if (!AsksFor(Payload->TryGetField(FString(*Pair.Key)))) continue;
		if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::String || !Pair.Value->TryGetString(Mode)) Mode = TEXT("elevated");
		if (ConsentStrictness(Mode) > ConsentStrictness(InOutConsent)) { InOutConsent = Mode; OutRaisedBy = FString(*Pair.Key); }
	}
}

// Does this capability declare somewhere to write? Answered from the canonical
// record's own input schema, using the SAME key predicate payload collection
// uses, so "path parameter" cannot mean two different things on the two sides of
// the gate. FAIL CLOSED when the schema is missing or unreadable.
bool DeclaresPathParameter(const FMcpCapabilityRecord& Record)
{
	if (!Record.InputSchema.IsValid())
	{
		return true;
	}
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
	{
		return true;
	}
	for (const auto& Pair : (*Properties)->Values)
	{
		if (McpCapabilityAuthorization::IsPathParameterKey(FString(*Pair.Key)))
		{
			return true;
		}
	}
	return false;
}

FString ActionSuffix(const FString& CapabilityId)
{
	int32 DotIndex = INDEX_NONE;
	return CapabilityId.FindLastChar(TEXT('.'), DotIndex) ? CapabilityId.RightChop(DotIndex + 1) : CapabilityId;
}

// Exactly the sub-action the domain handler will resolve for this request.
FString ResolveDispatchedAction(const FMcpPrequeueRequest& Request)
{
	return McpHandlerUtils::NormalizeAction(Request.DispatchAction, Request.Payload);
}

void CollectConsentNames(const FMcpCapabilityRecord& Record, TArray<FString>& Out)
{
	Out = Record.Aliases;
	for (const FMcpLegacyPair& Pair : Record.LegacyPairs)
	{
		Out.Add(Pair.Tool + TEXT(".") + Pair.Action);
	}
}

bool FindById(const FString& Id, const TSharedPtr<FJsonObject>& Payload, const FMcpCapabilityStore& Store,
              FMcpCapabilityDemand& OutDemand)
{
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (Record.Id.Equals(Id, ESearchCase::CaseSensitive))
		{
			ReadPolicy(Record, OutDemand.RequiredScope, OutDemand.ConsentMode);
			RaiseForPayload(Record, Payload, OutDemand.AlsoRequiredScopes);
			RaiseConsentForPayload(Record, Payload, OutDemand.ConsentMode, OutDemand.ConsentRaisedBy);
			OutDemand.CapabilityId = Record.Id;
			CollectConsentNames(Record, OutDemand.ConsentNames);
			OutDemand.bDeclaresPathParameter = DeclaresPathParameter(Record);
			return true;
		}
	}
	return false;
}
} // namespace

FMcpCapabilityDemand ResolveDemand(const FMcpPrequeueRequest& Request)
{
	// Defaults are Admin / no-consent: every path that fails to identify a
	// catalogue record leaves the demand at Admin.
	FMcpCapabilityDemand Demand;

	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!Store.IsReady())
	{
		return Demand;
	}

	if (!Request.CapabilityId.IsEmpty())
	{
		FindById(Request.CapabilityId, Request.Payload, Store, Demand);
		return Demand;
	}

	const FString Specific = ResolveDispatchedAction(Request);
	if (Specific.IsEmpty())
	{
		return Demand;
	}

	TArray<const FMcpCapabilityRecord*> Candidates;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (ActionSuffix(Record.Id).Equals(Specific, ESearchCase::IgnoreCase))
		{
			Candidates.Add(&Record);
			continue;
		}
		// A folded old name dispatches itself; the family record carrying that
		// pair is the record whose policy governs the call, so a scoped-token
		// principal calling an old name is not left at the Admin default.
		if (McpFindLegacyPair(Record, Specific) != nullptr)
		{
			Candidates.Add(&Record);
		}
	}

	// Narrow by the dispatch target. FAIL CLOSED when nothing agrees: a request
	// whose action does not belong to the parent tool it was sent to keeps the
	// Admin default, instead of borrowing an unrelated parent's cheaper policy.
	if (!Request.DispatchAction.IsEmpty())
	{
		TArray<const FMcpCapabilityRecord*> Narrowed;
		for (const FMcpCapabilityRecord* Record : Candidates)
		{
			if (Record->Parent.Equals(Request.DispatchAction, ESearchCase::IgnoreCase) ||
				Record->DispatchAction.Equals(Request.DispatchAction, ESearchCase::IgnoreCase))
			{
				Narrowed.Add(Record);
			}
		}
		if (Narrowed.Num() == 0)
		{
			return Demand;
		}
		Candidates = MoveTemp(Narrowed);
	}

	if (Candidates.Num() == 0)
	{
		return Demand;
	}

	// Ambiguity can only RAISE the bar: the strictest scope and the strictest
	// consent among the candidates win, and the capability that carries the
	// strictest consent is the one a grant must name.
	int32 BestScope = -1;
	int32 BestConsent = -1;
	// Only now may this leave its fail-closed default: one candidate declaring a
	// path parameter is enough to demand a provable target from every candidate.
	Demand.bDeclaresPathParameter = false;
	for (const FMcpCapabilityRecord* Record : Candidates)
	{
		Demand.bDeclaresPathParameter |= DeclaresPathParameter(*Record);
		EMcpCapabilityScope Scope = EMcpCapabilityScope::Admin;
		FString Consent;
		ReadPolicy(*Record, Scope, Consent);
		RaiseForPayload(*Record, Request.Payload, Demand.AlsoRequiredScopes);
		FString ConsentRaisedBy;
		RaiseConsentForPayload(*Record, Request.Payload, Consent, ConsentRaisedBy);
		if (ScopeStrictness(Scope) > BestScope)
		{
			BestScope = ScopeStrictness(Scope);
			Demand.RequiredScope = Scope;
		}
		if (ConsentStrictness(Consent) > BestConsent)
		{
			BestConsent = ConsentStrictness(Consent);
			Demand.ConsentMode = Consent;
			Demand.ConsentRaisedBy = ConsentRaisedBy;
			Demand.CapabilityId = Record->Id;
			CollectConsentNames(*Record, Demand.ConsentNames);
		}
	}
	return Demand;
}

FString ResolveActionClass(const FString& DispatchAction, const TSharedPtr<FJsonObject>& Payload)
{
	FMcpPrequeueRequest Request;
	Request.DispatchAction = DispatchAction;
	Request.Payload = Payload;

	const FMcpCapabilityDemand Demand = ResolveDemand(Request);
	if (Demand.CapabilityId.IsEmpty())
	{
		// Nothing in the catalogue matched. The gate answers Admin here because
		// it must fail closed; telemetry answers "unknown" because reporting an
		// unmatched action as administrative would misstate what ran.
		return TEXT("unknown");
	}

	switch (Demand.RequiredScope)
	{
	case EMcpCapabilityScope::Read:
		return TEXT("read");
	case EMcpCapabilityScope::Write:
		return TEXT("write");
	case EMcpCapabilityScope::Destructive:
		return TEXT("destructive");
	default:
		return TEXT("admin");
	}
}
} // namespace McpPrequeueGate
