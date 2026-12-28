// McpNativeGatewayExecuteRequest.cpp — see header for the accepted forms.

#include "MCP/Execute/McpNativeGatewayExecuteRequest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Execute/Request/McpExecuteAggregate.h"
#include "MCP/Execute/Request/McpExecuteBudget.h"
#include "MCP/Execute/Request/McpExecuteContractOptions.h"
#include "MCP/Execute/Request/McpExecuteVerify.h"
#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "MCP/Execute/Request/McpNativeGatewayReservedParams.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"

const TArray<FString>& McpExecutionOptionKeys()
{
	static const TArray<FString> Keys = {TEXT("idempotencyKey"), TEXT("expectedCatalogRevision"), TEXT("expectedRevisions"), TEXT("timeoutMs"),
		TEXT("pageCursor"), TEXT("expect"), TEXT("require"), TEXT("aggregate"), TEXT("select"),
		TEXT("omit"), TEXT("maxReplyChars"), TEXT("verify"), TEXT("generateTest"), TEXT("afterPlay")};
	return Keys;
}

namespace
{
TSharedPtr<FJsonObject> BuildGuidance(
	const TArray<FString>& Suggestions, const TSharedPtr<FJsonObject>& NextCall)
{
	TSharedPtr<FJsonObject> Guidance = MakeShared<FJsonObject>();
	Guidance->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(Suggestions));
	if (NextCall.IsValid())
	{
		Guidance->SetObjectField(TEXT("nextCall"), NextCall);
	}
	return Guidance;
}

FString ReadString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	FString Value;
	Object->TryGetStringField(Field, Value);
	return Value;
}
}

bool McpValidateExecutionOptions(
	const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError)
{
	if (!Options.IsValid())
	{
		return true;
	}
	const TArray<FString>& Supported = McpExecutionOptionKeys();
	for (const auto& Entry : Options->Values)
	{
		if (!Supported.Contains(FString(*Entry.Key)))
		{
			OutError = McpOptionError(FString(*Entry.Key), Supported,
				FString::Printf(TEXT("Unsupported execution option '%s'. Supported: [%s]"),
					*Entry.Key, *FString::Join(Supported, TEXT(", "))));
			return false;
		}
	}

	const TSharedPtr<FJsonValue> Timeout = Options->TryGetField(TEXT("timeoutMs"));
	if (Timeout.IsValid())
	{
		const bool bNumeric = Timeout->Type == EJson::Number;
		const double Value = bNumeric ? Timeout->AsNumber() : 0.0;
		const bool bWholeNumber = bNumeric && FMath::IsFinite(Value) &&
			Value == FMath::TruncToDouble(Value);
		if (!bWholeNumber || Value <= 0.0 || Value > static_cast<double>(McpMaxExecutionTimeoutMs))
		{
			OutError = McpRangeError(TEXT("timeoutMs"),
				FString::Printf(TEXT("options.timeoutMs must be an integer in 1..%lld"),
					McpMaxExecutionTimeoutMs));
			return false;
		}
	}

	// The cursor of a paged result's page block (McpNativeResultPages.cpp).
	const TSharedPtr<FJsonValue> Cursor = Options->TryGetField(TEXT("pageCursor"));
	if (Cursor.IsValid() && (Cursor->Type != EJson::String || Cursor->AsString().TrimStartAndEnd().IsEmpty() || Cursor->AsString().Len() > 64))
	{
		OutError = McpValidationError(TEXT("INVALID_OPTIONS"),
			TEXT("options.pageCursor must be the cursor string of a page block (1..64 characters)."), TEXT("/options/pageCursor"));
		return false;
	}

	// The key is 1..128 characters. Only the key NAME
	// was checked here, so a malformed value fell through to TryGetStringField in
	// McpNativeTransportGatewayExecute, left Context.IdempotencyId empty and took
	// the no-ledger path: a retry re-ran the mutation.
	// A dedup guard that cannot be honoured must refuse. It lives
	// in McpNativeGatewayIdempotency.cpp because this file is at the line ceiling,
	// as the expect and require checks live in Request/McpExecuteContractOptions.cpp.
	return McpValidateIdempotencyKeyOption(Options, OutError) && McpExecuteContracts::Validate(Options, OutError) &&
		McpExecuteAggregate::Validate(Options, OutError) && McpExecuteSelect::Validate(Options, OutError) &&
		McpExecuteBudget::Validate(Options, OutError) && McpExecuteVerify::Validate(Options, OutError);
}

namespace
{
bool ResolveFromCapabilityField(
	const FString& Capability, const FMcpCanonicalRecordIndex& Index,
	const FMcpCapabilityRecord*& OutRecord, FMcpSemanticError& OutError,
	TSharedPtr<FJsonObject>& OutGuidance)
{
	OutRecord = Index.FindById(Capability);
	if (OutRecord)
	{
		return true;
	}

	FString AliasTarget;
	switch (Index.ResolveAlias(Capability, AliasTarget))
	{
	case EMcpAliasResolution::Ambiguous:
		OutError = McpValidationError(TEXT("ALIAS_CONFLICT"),
			FString::Printf(TEXT("Alias '%s' resolves to more than one capability."), *Capability));
		return false;
	case EMcpAliasResolution::Unique:
		OutRecord = Index.FindById(AliasTarget);
		if (OutRecord)
		{
			return true;
		}
		break;
	case EMcpAliasResolution::Unknown:
	default:
		break;
	}

	FMcpUnknownActionGuide Guide = GatewayGuideUnknownCapability(Capability, Index.GetCapabilityIds());
	McpSearchSupport::SuggestBySearch(Guide);
	OutGuidance = BuildGuidance(Guide.Suggestions, Guide.NextCall);
	OutError = McpValidationError(TEXT("UNKNOWN_CAPABILITY"),
		FString::Printf(TEXT("Unknown capability '%s'. Call search before execute."), *Capability));
	return false;
}

bool ResolveFromLegacyFields(
	const FString& RequestedTool, const FString& Action, const FMcpCanonicalRecordIndex& Index,
	const FMcpCapabilityRecord*& OutRecord, FMcpSemanticError& OutError,
	TSharedPtr<FJsonObject>& OutGuidance)
{
	// The namespace a caller reads off a search row's capability ID (asset for asset.list) names its parent tool.
	const FString Tool = Index.ResolveToolNamespace(RequestedTool);
	OutRecord = Index.FindByLegacy(Tool, Action);
	if (!OutRecord) OutRecord = Index.FindByAliasPair(RequestedTool, Action);
	if (OutRecord)
	{
		return true;
	}
	const TArray<FString> Actions = Index.GetLegacyActionsForTool(Tool);
	if (Actions.Num() == 0)
	{
		OutGuidance = BuildGuidance({},
			GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString()));
		OutError = McpValidationError(TEXT("UNKNOWN_TOOL"),
			FString::Printf(TEXT("Unknown tool '%s'. Call search before execute."), *Tool));
		return false;
	}
	FMcpUnknownActionGuide Guide = GatewayGuideUnknownAction(
		Tool, Action, Actions, FMcpCapabilityStore::Get().GetParentsWithAction(Action));
	McpSearchSupport::SuggestBySearch(Guide);
	OutGuidance = BuildGuidance(Guide.Suggestions, Guide.NextCall);
	OutGuidance->SetArrayField(TEXT("availableActions"), McpHandlerUtils::ToJsonStringArray(Actions));
	OutError = McpValidationError(TEXT("UNKNOWN_ACTION"),
		FString::Printf(TEXT("Unknown action '%s' for tool '%s'.%s Call describe before execute."),
			*Action, *Tool, *Guide.Hint));
	return false;
}

}

bool McpParseGatewayExecuteRequest(
	const TSharedPtr<FJsonObject>& Params, FMcpGatewayExecuteRequest& OutRequest,
	FMcpSemanticError& OutError, TSharedPtr<FJsonObject>& OutGuidance)
{
	const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
	if (!Index.IsLoaded())
	{
		OutError = McpExecutionError(TEXT("CANONICAL_RECORDS_UNAVAILABLE"),
			FString::Printf(TEXT("Canonical capability records are unavailable: %s"),
				*Index.GetLoadError()),
			false);
		return false;
	}

	const FString Capability = ReadString(Params, TEXT("capability"));
	const FString Tool = ReadString(Params, TEXT("tool"));
	const FString Action = ReadString(Params, TEXT("action"));

	const FMcpCapabilityRecord* FromCapability = nullptr;
	if (!Capability.IsEmpty() &&
		!ResolveFromCapabilityField(Capability, Index, FromCapability, OutError, OutGuidance))
	{
		return false;
	}

	const FMcpCapabilityRecord* FromLegacy = nullptr;
	if (!Tool.IsEmpty() && !Action.IsEmpty() &&
		!ResolveFromLegacyFields(Tool, Action, Index, FromLegacy, OutError, OutGuidance))
	{
		return false;
	}

	if (FromCapability && FromLegacy && FromCapability->Id != FromLegacy->Id)
	{
		OutError = McpValidationError(TEXT("FORM_CONFLICT"),
			FString::Printf(TEXT("capability '%s' conflicts with tool/action '%s'"),
				*FromCapability->Id, *FromLegacy->Id));
		return false;
	}

	const FMcpCapabilityRecord* Record = FromCapability ? FromCapability : FromLegacy;
	if (!Record)
	{
		// describe {} lists the parent tools; a tool sent with no action (a small model sent manage_gas and its params
		// only) gets describe {tool}, which lists that tool's actions: the one step it is missing.
		const bool bToolOnly = !Tool.IsEmpty() && Action.IsEmpty() && Capability.IsEmpty();
		// When the params sent fit one action of that tool, the nextCall is that action's contract, not the whole list.
		const TSharedPtr<FJsonObject>* Sent = nullptr;
		const bool bSent = Params->TryGetObjectField(TEXT("params"), Sent) && Sent;
		const FString Fit = bToolOnly && bSent ? McpToolActionFitting(Tool, *Sent) : FString();
		// Neither a tool nor a capability (a small model sent params alone): the one capability that declares them all.
		const FMcpCapabilityRecord* Fits = Tool.IsEmpty() && Capability.IsEmpty() && bSent ? McpRecordFitting(FString(), *Sent) : nullptr;
		const TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), bToolOnly ? Tool : FString(), Fit, FString());
		if (Fits) Next->SetStringField(TEXT("capability"), Fits->Id);
		OutGuidance = BuildGuidance({}, Next);
		OutError = McpValidationError(TEXT("UNKNOWN_CAPABILITY"), !Fit.IsEmpty()
			? FString::Printf(TEXT("execute names tool '%s' but no action; the params sent fit its action '%s': send the nextCall for its contract, then execute with tool and action."), *Tool, *Fit)
			: bToolOnly ? FString::Printf(TEXT("execute names tool '%s' but no action: send the nextCall to list its actions, then execute with tool and action."), *Tool)
			: Fits ? FString::Printf(TEXT("execute names no capability; the params sent fit '%s': send the nextCall for its contract, then execute with that capability."), *Fits->Id)
			: FString(TEXT("execute requires either capability or tool + action. Call describe with no arguments to list the parent tools, or search to find a capability.")));
		return false;
	}

	// Bind the resolved capability id now so a later param/option failure still
	// carries it (the receipt then keeps its capability + revision triple).
	OutRequest.CapabilityId = Record->Id;
	// The names the call used (resolvedFromAlias / migratedFrom): a reply names
	// what actually ran only when the two differ.
	OutRequest.Provenance = MakeShared<FJsonObject>();
	if (FromCapability && !Capability.Equals(Record->Id, ESearchCase::CaseSensitive))
	{
		OutRequest.Provenance->SetStringField(TEXT("resolvedFromAlias"), Capability);
	}
	if (FromLegacy)
	{
		TSharedPtr<FJsonObject> Legacy = MakeShared<FJsonObject>();
		Legacy->SetStringField(TEXT("tool"), Tool);
		Legacy->SetStringField(TEXT("action"), Action);
		OutRequest.Provenance->SetObjectField(TEXT("migratedFrom"), Legacy);
	}

	TSharedPtr<FJsonObject> ActionParams;
	const TSharedPtr<FJsonValue> RawParams = Params->TryGetField(TEXT("params"));
	if (RawParams.IsValid() && RawParams->Type != EJson::Null)
	{
		if (RawParams->Type != EJson::Object)
		{
			OutError = McpValidationError(TEXT("INVALID_PARAMS"), TEXT("params must be an object."));
			return false;
		}
		ActionParams = RawParams->AsObject();
	}
	else
	{
		ActionParams = MakeShared<FJsonObject>();
	}
	// The echoed `params.action` is compared against the action the request
	// actually names: the gateway-level `action` for the legacy form, otherwise
	// the resolved record's advertised primary pair (a capability-form call has
	// no gateway action). Without this, the capability form would refuse an
	// echo the legacy form accepts.
	FString NamedAction = Action;
	if (NamedAction.IsEmpty() && Record->LegacyPairs.Num() > 0)
	{
		NamedAction = Record->LegacyPairs[0].Action;
	}
	if (!McpRejectReservedParams(ActionParams, NamedAction, OutError))
	{
		return false;
	}

	TSharedPtr<FJsonObject> Options;
	const TSharedPtr<FJsonValue> RawOptions = Params->TryGetField(TEXT("options"));
	if (RawOptions.IsValid() && RawOptions->Type != EJson::Null)
	{
		if (RawOptions->Type != EJson::Object)
		{
			OutError = McpValidationError(TEXT("INVALID_OPTIONS"), TEXT("options must be an object."));
			return false;
		}
		Options = RawOptions->AsObject();
	}
	if (!McpValidateExecutionOptions(Options, OutError))
	{
		return false;
	}

	OutRequest.Record = Record;
	OutRequest.Params = ActionParams;
	OutRequest.Options = Options;
	return true;
}
