// McpNativeGatewayValidation.cpp — see header for the normative stage order.

#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "Editor.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Execute/McpNativeGatewayExecuteRequest.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewaySchemaKeywords.h"
#include "MCP/Execute/McpNativeGatewaySchemaValidation.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Execute/Request/McpNativeGatewayStringLimits.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "MCP/DynamicTools/McpDynamicToolManager.h"
#include "MCP/Registry/McpToolDefinition.h"
#include "MCP/Registry/McpToolRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace
{
// A well-formed catalog
// revision digest is 1..64 lowercase hex characters. Anything else is malformed.
bool IsCatalogRevisionDigest(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > 64)
	{
		return false;
	}
	for (const TCHAR Ch : Value)
	{
		const bool bHex = (Ch >= '0' && Ch <= '9') || (Ch >= 'a' && Ch <= 'f');
		if (!bHex)
		{
			return false;
		}
	}
	return true;
}
}

TSharedPtr<FJsonObject> ValidateAndResolveGatewayExecute(
	const TSharedPtr<FJsonObject>& GatewayParams,
	const FMcpToolRegistry& Registry, const FMcpDynamicToolManager& ToolManager,
	FMcpReceiptContext& Context, FMcpGatewayExecutePlan& OutPlan)
{
	if (!GatewayParams.IsValid())
	{
		return McpBuildErrorReceipt(FString(),
			McpValidationError(TEXT("INVALID_PARAMS"), TEXT("execute requires an arguments object.")),
			Context);
	}

	FMcpGatewayExecuteRequest Request;
	FMcpSemanticError Error;
	TSharedPtr<FJsonObject> Guidance;
	const bool bParsed = McpParseGatewayExecuteRequest(GatewayParams, Request, Error, Guidance);
	Context.Provenance = Request.Provenance;
	if (!bParsed)
	{
		return McpBuildErrorReceipt(Request.CapabilityId, Error, Context, Guidance);
	}
	// The read-only tool runs reads only; a change goes to 'unreal', which a chat app may ask its user to confirm.
	if (McpModern::Current().bReadOnlyTool && !Request.Record->Effect.Equals(TEXT("read"), ESearchCase::IgnoreCase))
	{
		const TSharedPtr<FJsonObject> ToUnreal = MakeShared<FJsonObject>();
		ToUnreal->SetStringField(TEXT("nextTool"), TEXT("unreal"));
		ToUnreal->SetObjectField(TEXT("nextCall"), GatewayParams);
		return McpBuildErrorReceipt(Request.CapabilityId, McpValidationError(TEXT("READ_ONLY_TOOL"),
			FString::Printf(TEXT("'%s' changes the editor (effect: %s), and unreal_look only reads. Send this same call to "
				"the unreal tool. Nothing was changed."), *Request.CapabilityId, *Request.Record->Effect)), Context, ToUnreal);
	}

	const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
	const FString ParentTool = Request.Record->Parent;
	const FString LegacyAction = Index.GetLegacyActionForCapability(Request.CapabilityId);

	FMcpToolDefinition* Tool = Registry.FindTool(ParentTool);
	if (!Tool)
	{
		return McpBuildErrorReceipt(Request.CapabilityId,
			McpValidationError(TEXT("UNKNOWN_TOOL"),
				FString::Printf(TEXT("Parent tool '%s' is not registered on this surface."), *ParentTool)),
			Context);
	}

	if (!ToolManager.IsToolEnabled(ParentTool))
	{
		return McpBuildErrorReceipt(Request.CapabilityId,
			McpCapabilityError(TEXT("TOOL_DISABLED"), TEXT("CAPABILITY_DISABLED"),
				FString::Printf(TEXT("Capability '%s' is disabled or unavailable."), *Request.CapabilityId),
				false),
			Context, GatewayDisabledCapabilityGuidance(ParentTool));
	}

	// Canonical per-action schemas mostly omit `action` (the action IS the
	// capability), so it is injected for validation only where declared.
	const TSharedPtr<FJsonObject> InputSchema = Request.Record->InputSchema;
	// A folded family: an old name implies selector values, pinned before
	// defaults and validation so the folded contract accepts the old call.
	// A caller who names the
	// old action AND sends a disagreeing selector value is contradictory, not
	// legacy — refuse instead of letting the mismatch ride into the handler.
	// An alias a member declared stands for that member's old name.
	const FString RequestedAction = McpRequestedLegacyAction(GatewayParams, *Request.Record);
	TSharedPtr<FJsonObject> SentParams = MakeShared<FJsonObject>();
	if (Request.Params.IsValid())
	{
		SentParams->Values = Request.Params->Values;
	}
	FString ConflictKey, PinnedValue, SentValue;
	if (!McpApplyFoldedPins(*Request.Record, RequestedAction, Request.Params, &ConflictKey, &PinnedValue))
	{
		// Name the pinned value and hand back the primary action with the same
		// params: "conflicts with the
		// one supplied" left a caller with nothing to try next.
		SentParams->TryGetStringField(ConflictKey, SentValue);
		TSharedPtr<FJsonObject> ConflictGuidance = GatewaySchemaGuidance(ParentTool, LegacyAction, TEXT("/") + ConflictKey);
		TSharedPtr<FJsonObject> NextCall = GatewayBuildNextCall(TEXT("execute"), ParentTool, LegacyAction, FString());
		NextCall->SetObjectField(TEXT("params"), SentParams);
		ConflictGuidance->SetObjectField(TEXT("nextCall"), NextCall);
		return McpBuildErrorReceipt(Request.CapabilityId,
			McpValidationError(TEXT("INVALID_PARAMETER_VALUE"),
				FString::Printf(TEXT("'%s' always runs with %s \"%s\", but the call sent %s \"%s\". '%s' takes any %s: nextCall runs it with these params."),
					*RequestedAction, *ConflictKey, *PinnedValue, *ConflictKey, *SentValue, *LegacyAction, *ConflictKey),
				TEXT("/") + ConflictKey),
			Context, ConflictGuidance);
	}
	// Before defaults fill the selector in.
	McpInferFoldSelector(*Request.Record, Request.Params);
	TArray<FString> SentNames;
	if (Request.Params.IsValid())
	{
		for (const auto& Pair : Request.Params->Values)
		{
			SentNames.Add(FString(*Pair.Key));
		}
	}
	TSharedPtr<FJsonObject> WithDefaults = McpCoerceCanonicalVectorShapes(
		McpApplyCanonicalSchemaDefaults(Request.Params, InputSchema), InputSchema);
	OutPlan.Warnings = McpUnreadVariantParams(*Request.Record, SentNames, WithDefaults);

	TSharedPtr<FJsonObject> ToValidate = MakeShared<FJsonObject>();
	ToValidate->Values = WithDefaults->Values;
	if (McpSchemaDeclaresProperty(InputSchema, TEXT("action")))
	{
		ToValidate->SetStringField(TEXT("action"), LegacyAction);
	}

	// A folded family's union schema keeps only what every variant requires; the variant that will
	// run is held to its own record's requirements as well.
	// Last, every string and key the call sends is held to its maxLength or the FName limit, boundary
	// interiors included: an 1100-character tag reached FName(*Tag) and the engine assert closed the editor.
	FMcpSchemaViolationDetail Violation;
	// An old name dispatches itself; the primary maps its selector to the bridge action the handlers already implement.
	// Empty when the selector's value maps to none.
	const FString DispatchTarget = McpResolveDispatchAction(*Request.Record, RequestedAction, WithDefaults, LegacyAction);
	if (!McpValidateObjectAgainstCanonicalSchema(ToValidate, InputSchema, Violation)
		|| !McpCheckVariantRequirements(*Request.Record, DispatchTarget, WithDefaults, Violation)
		|| !McpCheckInputStringLengths(ToValidate, InputSchema, Violation))
	{
		const FString Code = McpSchemaViolationCode(Violation.Reason);
		// The union schema named every member's parameters; the text names what this call's member reads, as allowedParameters does.
		if (FString Unknown = Violation.Pointer; Violation.Reason == EMcpSchemaViolation::Undeclared && !DispatchTarget.IsEmpty() &&
			Unknown.RemoveFromStart(TEXT("/")) && ToValidate->HasField(Unknown))
		{
			Violation.Message = McpSchemaKeywords::DescribeUndeclaredParameter(Unknown, GatewayActionProperties(*Request.Record, DispatchTarget));
		}
		// A missing selector whose sent params fit several variants names those (a struct node's params fit two edits).
		const TArray<FString> Fits = Violation.Pointer == TEXT("/") + Request.Record->DispatchBySelector
			? McpFoldSelectorCandidates(*Request.Record, Request.Params) : TArray<FString>();
		const TSharedPtr<FJsonObject> WhatNext = GatewaySchemaViolationGuidance(
			ParentTool, DispatchTarget.IsEmpty() ? LegacyAction : DispatchTarget, Violation.Pointer, *Request.Record, Request.Params);
		FString Query;
		WhatNext->GetObjectField(TEXT("nextCall"))->TryGetStringField(TEXT("query"), Query);
		// The violation, the capability it is for, and where the contract is, or what finds the capability that was meant
		// (in the text too: a script's refusal is its text alone).
		const FString Message = FString::Printf(TEXT("%s%s for %s. %s"), *Violation.Message,
			Fits.Num() > 1 ? *FString::Printf(TEXT(" (the params sent fit %s)"), *FString::Join(Fits, TEXT(" or "))) : TEXT(""),
			*Request.CapabilityId, Query.IsEmpty() ? TEXT("Call describe before execution.") : *FString::Printf(TEXT("Another capability may do that: search '%s'."), *Query));
		FMcpSemanticError SchemaError = Violation.Reason == EMcpSchemaViolation::Range
			? McpRangeError(Violation.Pointer, Message)
			: McpValidationError(Code, Message, Violation.Pointer);
		return McpBuildErrorReceipt(Request.CapabilityId, SchemaError, Context, WhatNext);
	}

	// Availability gate: McpCheckBuildGate refuses an integration switched off, a feature the record's compiled list names
	// that this build left out, or an engine role nothing plays on this engine; McpCheckEditorStateGate refuses a change
	// (any effect but read) while Live Coding compiles or while Play runs when its editorStates name no play state, and a
	// capability that needs a running world in plain edit mode; refused up front instead of failing deep in a handler.
	{
		FString GateCode;
		FString GateMessage;
		if (!McpCheckBuildGate(*Request.Record, GateCode, GateMessage))
		{
			return McpBuildErrorReceipt(Request.CapabilityId, McpValidationError(GateCode, GateMessage), Context, nullptr);
		}
		// A retry under an idempotency key is answered by the key's earlier call first: one still running holds Play
		// (a settle simulates), and a finished one is replayed whatever the editor is doing now. The plan names the call
		// either way, for the ledger row of a refusal that is sent.
		OutPlan.bAfterPlay = Request.Options.IsValid() && Request.Options->HasField(TEXT("afterPlay")) && Request.Options->GetBoolField(TEXT("afterPlay"));
		if (OutPlan.bAfterPlay && McpIsAboutThisPlay(*Request.Record, DispatchTarget))
		{
			return McpBuildErrorReceipt(Request.CapabilityId, McpValidationError(TEXT("INVALID_OPTIONS"),
				TEXT("options.afterPlay waits for Play to end, and this call is for the Play that runs now. Send it without afterPlay."), TEXT("/options/afterPlay")), Context);
		}
		if (!McpCheckEditorStateGate(*Request.Record, GateCode, GateMessage, Context.Caller, Context.Client) &&
			!(OutPlan.bAfterPlay && GateCode == TEXT("EDITOR_STATE_MISMATCH") && McpHandlerUtils::IsPlaySessionRunning()))
		{
			OutPlan.EditorStateRefusal = McpBuildErrorReceipt(Request.CapabilityId, McpValidationError(GateCode, GateMessage), Context, nullptr);
			if (Context.IdempotencyId.IsEmpty())
			{
				OutPlan.CapabilityId = Request.CapabilityId;
				OutPlan.Arguments = Request.Params;
				return OutPlan.EditorStateRefusal;
			}
		}
	}
	// Pre-dispatch policy seam: a client that pinned the catalog revision
	// it planned against is refused before dispatch if the live digest moved on,
	// so a stale call never reaches the subsystem queue or editor work.
	if (Request.Options.IsValid() && Request.Options->HasField(TEXT("expectedCatalogRevision")))
	{
		const FString Current = FMcpCanonicalRecordIndex::Get().GetCatalogRevision();
		// TryGetStringField silently coerces a JSON number to its digits (so 12345
		// would read as the hex-looking "12345"), so the JSON type is checked
		// explicitly: only a genuine string is a candidate pin.
		const TSharedPtr<FJsonValue>* PinValue = Request.Options->Values.Find(TEXT("expectedCatalogRevision"));
		const bool bIsStringPin = PinValue != nullptr && PinValue->IsValid()
			&& (*PinValue)->Type == EJson::String;
		const FString Expected = bIsStringPin ? (*PinValue)->AsString() : FString();
		if (!IsCatalogRevisionDigest(Expected))
		{
			// Fail closed: a present-but-malformed pin (non-string / empty / non-hex
			// / over-length) is a validation error, never coerced into a stale-state
			// refusal, and can never skip the stale guard and reach the subsystem
			// queue or editor work.
			return McpBuildErrorReceipt(Request.CapabilityId,
				McpValidationError(TEXT("INVALID_OPTIONS"),
					TEXT("options.expectedCatalogRevision must be a lowercase hex catalog-revision digest of 1..64 characters."),
					TEXT("/options/expectedCatalogRevision")),
				Context);
		}
		if (Expected != Current)
		{
			return McpBuildErrorReceipt(Request.CapabilityId,
				McpStaleStateError(
					FString::Printf(
						TEXT("The capability catalog revision changed since it was read (expected '%s', current '%s'). Re-run search or describe and retry."),
						*Expected, *Current),
					Current, Expected),
				Context);
		}
	}

	// The live-state pins are shape-checked here so a malformed envelope
	// is refused before dispatch, but the revision COMPARISON is deliberately not
	// done here — it belongs on the game thread immediately before mutation,
	// because a transport-thread snapshot is already stale by dispatch time.
	FMcpSemanticError RevisionError;
	if (!McpParseExpectedRevisions(Request.Options, OutPlan.ExpectedRevisions, RevisionError))
	{
		return McpBuildErrorReceipt(Request.CapabilityId, RevisionError, Context);
	}

	// An unmapped selector fails closed rather than dispatching the primary.
	if (DispatchTarget.IsEmpty())
	{
		return McpBuildErrorReceipt(Request.CapabilityId,
			McpValidationError(TEXT("INVALID_PARAMETER_VALUE"),
				TEXT("The selector value does not map to an action on this capability.")),
			Context, GatewaySchemaGuidance(ParentTool, LegacyAction, FString()));
	}

	// A grant naming a folded old pair authorizes that pair's operation only;
	// the dispatch target must agree with it.
	// Scoped to consent-bearing policies, so a grant the caller sent for a
	// policy-`none` capability cannot refuse the call that needs no grant.
	FString RecordConsentMode = TEXT("none");
	if (Request.Record->Policy.IsValid())
	{
		Request.Record->Policy->TryGetStringField(TEXT("consent"), RecordConsentMode);
	}
	const TSharedPtr<FJsonObject>* ConsentField = nullptr;
	if (RecordConsentMode != TEXT("none")
		&& GatewayParams->TryGetObjectField(TEXT("consent"), ConsentField) && ConsentField)
	{
		FString GrantedCapability;
		FString GrantedPairName;
		if ((*ConsentField)->TryGetStringField(TEXT("capability"), GrantedCapability)
			&& !McpFoldedGrantMatchesDispatch(*Request.Record, GrantedCapability, DispatchTarget, GrantedPairName))
		{
			return McpBuildErrorReceipt(Request.CapabilityId,
				McpValidationError(TEXT("CONSENT_REQUIRED"),
					FString::Printf(
						TEXT("The consent grant names '%s', which authorizes that operation only; this call dispatches '%s'. Re-run with consent naming the capability id '%s' to authorize the family."),
						*GrantedPairName, *DispatchTarget, *Request.Record->Id)),
				Context, GatewaySchemaGuidance(ParentTool, DispatchTarget, FString()));
		}
	}

	TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
	Arguments->Values = WithDefaults->Values;
	Arguments->SetStringField(TEXT("action"), DispatchTarget);

	OutPlan.CapabilityId = Request.CapabilityId;
	OutPlan.ParentTool = ParentTool;
	OutPlan.LegacyAction = DispatchTarget;
	OutPlan.DispatchAction = ParentTool;
	OutPlan.Arguments = Arguments;
	OutPlan.OutputSchema = Request.Record->OutputSchema;
	return nullptr;
}

// McpProjectCanonicalOutput lives in McpNativeGatewayOutputProjection.cpp.

TSharedPtr<FJsonObject> ValidateGatewayExecuteOutput(
	const FString& CapabilityId, const TSharedPtr<FJsonObject>& OutputSchema,
	const TSharedPtr<FJsonObject>& CanonicalOutput, const TSharedPtr<FJsonObject>& RawResult,
	const FMcpReceiptContext& Context)
{
	if (!OutputSchema.IsValid())
	{
		return nullptr;
	}

	FMcpSchemaViolationDetail Violation;
	if (McpValidateObjectAgainstCanonicalSchema(CanonicalOutput, OutputSchema, Violation))
	{
		return nullptr;
	}

	FMcpSemanticError Error = McpOutputError(TEXT("OUTPUT_SCHEMA_VIOLATION"),
		FString::Printf(TEXT("Capability '%s' returned a result its output schema refuses: %s"),
			*CapabilityId, *Violation.Message),
		Violation.Pointer);
	// The raw handler payload is retained verbatim so a schema violation never
	// discards the structured detail Unreal actually reported.
	Error.UnrealDetail = RawResult;
	return McpBuildErrorReceipt(CapabilityId, Error, Context);
}
