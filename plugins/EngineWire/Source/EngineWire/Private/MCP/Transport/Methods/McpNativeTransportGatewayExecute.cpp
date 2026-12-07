// McpNativeTransportGatewayExecute.cpp — canonical execute for the 'unreal' tool
//
// Split out of McpNativeTransportGateway.cpp (beside it) so discovery (search/describe) and
// execute evolve independently. Session validation, dynamic tool state, the
// local-tool intercept and the subsystem queue all stay on their existing paths.

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Execute/McpNativeReceiptEnrichment.h"
#include "MCP/Execute/McpNativeGatewayAuthorization.h"
#include "MCP/Execute/Request/McpExecuteAggregate.h"
#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "MCP/Execute/Request/McpExecuteContractOptions.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewayExecuteReceiptBuild.h"
#include "MCP/Protocol/McpModernConsent.h"
#include "Core/Security/McpConsentWindows.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Foundation/McpIdempotencyLedger.h"
#include "MCP/Ledger/McpReceiptLedger.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

void FMcpNativeTransport::HandleGatewayExecute(
	const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonValue>& Id,
	FSocket* ClientSocket, const FString& SessionId, const FString& CorsOrigin,
	const TSharedPtr<FJsonValue>& ProgressToken)
{
	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	FMcpReceiptContext Context;
	Context.CorrelationId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	Context.RequestId = McpCanonicalizeRequestId(Id);
	Context.QueueRequestId = FGuid::NewGuid().ToString();
	Context.StartTimeSeconds = FPlatformTime::Seconds();
	TSharedPtr<FJsonObject> ExecOptions;
	{
		const TSharedPtr<FJsonObject>* Options = nullptr;
		if (Params.IsValid() && Params->TryGetObjectField(TEXT("options"), Options) && Options)
		{
			ExecOptions = *Options;
			(*Options)->TryGetStringField(TEXT("idempotencyKey"), Context.IdempotencyId);
			const TSharedPtr<FJsonObject>* Aggregate = nullptr;
			Context.Aggregate = (*Options)->TryGetObjectField(TEXT("aggregate"), Aggregate) && Aggregate ? *Aggregate : nullptr;
			Context.Shape = McpExecuteSelect::Wants(*Options) ? *Options : nullptr;
		}
	}

	auto SendReceipt = [&](const TSharedPtr<FJsonObject>& Receipt)
	{
		const bool bSucceeded = McpReceiptSucceeded(Receipt);
		FString ErrorCode;
		Receipt->TryGetStringField(TEXT("errorCode"), ErrorCode);
		const TSharedPtr<FJsonObject> ToolResult = FMcpJsonRpc::BuildToolResult(
			bSucceeded, McpReceiptMessage(Receipt), Receipt, ErrorCode);
		const FString Body = FMcpJsonRpc::BuildResponse(Id, ToolResult);
		SendHttpResponse(ClientSocket, 200, TEXT("application/json"), Body, {}, CorsOrigin);
		ClientSocket->Close();
		if (SocketSub) SocketSub->DestroySocket(ClientSocket);
	};

	// Every validation stage runs before anything is queued: an invalid request
	// can never reach editor work.
	FMcpGatewayExecutePlan Plan;
	const TSharedPtr<FJsonObject> ValidationError = ValidateAndResolveGatewayExecute(
		Params, FMcpToolRegistry::Get(), ToolManager, Context, Plan);
	if (ValidationError.IsValid())
	{
		UE_LOG(LogMcpNativeTransport, Verbose,
			TEXT("gateway execute rejected before dispatch (correlationId=%s)"), *Context.CorrelationId);
		SendReceipt(ValidationError);
		return;
	}
	Context.ExpectedRevisions = Plan.ExpectedRevisions;
	Context.GatewayWarnings = Plan.Warnings;
	Context.Params = Plan.Arguments; // what a read-back is compared with (Request/McpExecuteVerify.h)
	// search's and describe's paging fields mean nothing to execute: a caller that sent one meant to cap or page this
	// reply, so it is told how execute does that rather than having the field dropped without a word.
	for (const TCHAR* Field : {TEXT("maxBytes"), TEXT("limit"), TEXT("offset"), TEXT("cursor")})
	{
		if (Params->HasField(Field))
		{
			Context.GatewayWarnings.Add(FString::Printf(TEXT("%s is a search and describe field and was not used here: on execute, "
				"options.aggregate counts a long list instead of returning it, and a reply too large for one message comes in "
				"pages (options.pageCursor)."), Field));
		}
	}
	// Who may page through the result if it is too large for one reply: this principal, capability and params.
	Context.PageOwner = MakeShared<FMcpPageOwner>();
	Context.PageOwner->Principal = GetSessionPrincipal(SessionId).Identity;
	Context.PageOwner->CapabilityId = Plan.CapabilityId;
	Context.PageOwner->Fingerprint = McpCanonicalFingerprint(Plan.CapabilityId, Plan.Arguments);
	// The continuation repeats this call's own routing, so it resolves to the same plan: sent by capability, a folded
	// old name's call lost the selector that name pins, and its fingerprint no longer matched.
	Context.PageOwner->Call = MakeShared<FJsonObject>();
	for (const TCHAR* Key : {TEXT("capability"), TEXT("tool"), TEXT("action"), TEXT("params")})
	{
		if (const TSharedPtr<FJsonValue> Value = Params->TryGetField(Key))
		{
			Context.PageOwner->Call->SetField(Key, Value);
		}
	}

	// A page cursor reads on through a result too large for one reply (McpNativeResultPages.cpp). Nothing runs again:
	// scope still holds for every page, but consent was the first call's and is not asked twice.
	const TSharedPtr<FJsonObject>* PageOptions = nullptr;
	FString PageCursor;
	if (Params->TryGetObjectField(TEXT("options"), PageOptions) && PageOptions &&
		(*PageOptions)->TryGetStringField(TEXT("pageCursor"), PageCursor))
	{
		const FMcpCapabilityPrincipal Principal = GetSessionPrincipal(SessionId);
		FMcpPrequeueRequest ScopeRequest;
		ScopeRequest.Principal = &Principal;
		ScopeRequest.CapabilityId = Plan.CapabilityId;
		ScopeRequest.DispatchAction = Plan.DispatchAction;
		ScopeRequest.Payload = Plan.Arguments;
		FMcpAuthorizationDecision Scope =
			McpCapabilityAuthorization::CheckScope(Principal, McpPrequeueGate::ResolveDemand(ScopeRequest));
		// The project and the paths as well: a principal narrowed since the first page reads none it may no longer.
		if (Scope.bAllowed) Scope = McpCapabilityAuthorization::CheckProject(Principal, FApp::GetProjectName());
		if (Scope.bAllowed) Scope = McpCapabilityAuthorization::CheckPaths(Principal,
			McpCapabilityAuthorization::CollectPayloadPaths(Plan.Arguments, Principal.IsPathRestricted()).Paths);
		if (!Scope.bAllowed)
		{
			SendReceipt(McpBuildErrorReceipt(Plan.CapabilityId, McpAuthorizationSemanticError(Scope), Context));
			return;
		}
		FMcpResultPage Page;
		const FString Refusal = McpNextResultPage(PageCursor, *Context.PageOwner, McpReplyCharBudget, Page);
		if (!Refusal.IsEmpty())
		{
			TSharedPtr<FJsonObject> Guidance = MakeShared<FJsonObject>();
			Guidance->SetObjectField(TEXT("nextCall"),
				GatewayBuildNextCall(TEXT("describe"), Plan.ParentTool, Plan.LegacyAction, FString()));
			SendReceipt(McpBuildErrorReceipt(Plan.CapabilityId, McpExecutionError(Refusal, Refusal == TEXT("PAGE_CURSOR_EXPIRED")
				? TEXT("The page cursor has expired or was never issued: run the call again without pageCursor for a fresh first page.")
				: TEXT("The page cursor belongs to another call: send the same capability and params as the call that returned it."), false),
				Context, Guidance));
			return;
		}
		// The slice is the page: the receipt does not page it again. Under options.select a page is sized on the selected
		// rows of the first page, and a later page whose rows select less of could be cut once more, its tail lost
		// behind a page block that still counted it.
		FMcpReceiptContext PageContext = Context;
		PageContext.PageOwner.Reset();
		const TSharedPtr<FJsonObject> Receipt = McpBuildGatewayExecuteReceipt(Plan.CapabilityId, Plan.OutputSchema, PageContext, true,
			FString(), Page.Result, FString());
		Receipt->SetObjectField(TEXT("page"), Page.Page);
		SendReceipt(Receipt);
		return;
	}

	// A call that already failed the same way three times in a row is not run again.
	// Before the policy gate, so nobody is asked to approve a call that is then refused.
	const FString Repeated = McpLoopGuardRefusal(Context.PageOwner);
	if (!Repeated.IsEmpty())
	{
		TSharedPtr<FJsonObject> Guidance = MakeShared<FJsonObject>();
		Guidance->SetObjectField(TEXT("nextCall"),
			GatewayBuildNextCall(TEXT("describe"), Plan.ParentTool, Plan.LegacyAction, FString()));
		SendReceipt(McpBuildErrorReceipt(Plan.CapabilityId, McpValidationError(TEXT("REPEATED_FAILURE"), Repeated), Context, Guidance));
		return;
	}

	// The same pre-queue security gate the WebSocket bridge applies, so both
	// transports refuse identically, with the identical typed error, before any
	// editor work is queued. It runs before the local-tool intercept so a local
	// tool is held to the same policy as a queued one.
	{
		const FMcpCapabilityPrincipal Principal = GetSessionPrincipal(SessionId);
		FMcpPrequeueRequest AuthRequest;
		AuthRequest.Principal = &Principal;
		AuthRequest.CapabilityId = Plan.CapabilityId;
		AuthRequest.DispatchAction = Plan.DispatchAction;
		AuthRequest.Payload = Plan.Arguments;
		AuthRequest.RequestId = Context.QueueRequestId;
		AuthRequest.bRequireIssuedNonce = true; // describe and the consent ask mint every nonce this door accepts
		const TSharedPtr<FJsonObject>* ConsentField = nullptr;
		if (Params.IsValid() && Params->TryGetObjectField(TEXT("consent"), ConsentField) && ConsentField)
		{
			AuthRequest.Consent = *ConsentField;
		}

		FMcpAuthorizationDecision Decision = McpPrequeueGate::Authorize(AuthRequest);
		// A 2026-07-28 call that lacks only its grant asks the user through the client (McpModernConsent); their yes
		// is the grant. The gate runs scope before consent, so nobody is asked about a call they could not make.
		McpModernConsent::FOutcome Asked;
		if (!Decision.bAllowed && Decision.ErrorCode == McpAuthorizationCodes::ConsentRequired && !AuthRequest.Consent.IsValid())
		{
			const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(AuthRequest);
			Asked = McpModernConsent::Resolve(Principal.Identity, Plan.CapabilityId, Demand.ConsentMode,
				Plan.ParentTool + TEXT(".") + Plan.LegacyAction, Plan.Arguments, FMcpConsentWindows::OfferFor(Demand, Plan.Arguments));
			if (Asked.Ask.IsValid() || Asked.bInvalidState)
			{
				SendHttpResponse(ClientSocket, 200, TEXT("application/json"), Asked.bInvalidState
					? McpModernConsent::InvalidStateError(Id) : FMcpJsonRpc::BuildResponse(Id, Asked.Ask), {}, CorsOrigin);
				ClientSocket->Close();
				if (SocketSub) SocketSub->DestroySocket(ClientSocket);
				return;
			}
			if (Asked.Grant.IsValid())
			{
				AuthRequest.Consent = Asked.Grant;
				Decision = McpPrequeueGate::Authorize(AuthRequest);
			}
			else if (!Asked.Declined.IsEmpty())
			{
				Decision.Message = Asked.Declined;
			}
		}
		if (!Decision.bAllowed)
		{
			UE_LOG(LogMcpNativeTransport, Warning,
				TEXT("gateway execute refused by policy before dispatch (%s, correlationId=%s)"),
				*Decision.ErrorCode, *Context.CorrelationId);
			// Not after the user said no: describe's
			// grant would run what they just refused.
			// A consent a parameter raised (sample_motion's calls) is minted by describing that parameter.
			TSharedPtr<FJsonObject> Guidance = MakeShared<FJsonObject>();
			Guidance->SetObjectField(TEXT("nextCall"), GatewayBuildNextCall(TEXT("describe"), Plan.ParentTool, Plan.LegacyAction,
				Decision.ErrorCode == McpAuthorizationCodes::ConsentRequired ? McpPrequeueGate::ResolveDemand(AuthRequest).ConsentRaisedBy : FString()));
			const TSharedPtr<FJsonObject> Refusal = McpBuildErrorReceipt(Plan.CapabilityId, McpAuthorizationSemanticError(Decision), Context,
				Asked.Declined.IsEmpty() ? Guidance : TSharedPtr<FJsonObject>());
			McpLedgerRecord(Plan.CapabilityId, GetSessionPrincipal(SessionId).Identity, Plan.Arguments, TEXT("refused"), Refusal);
			SendReceipt(Refusal);
			return;
		}
		// The receipt names the window that let this call run without a grant, and what it has left.
		if (!Decision.ConsentWindow.IsEmpty())
		{
			if (!Context.Provenance.IsValid()) Context.Provenance = MakeShared<FJsonObject>();
			TSharedPtr<FJsonObject> Window = MakeShared<FJsonObject>();
			Window->SetStringField(TEXT("id"), Decision.ConsentWindow);
			Window->SetNumberField(TEXT("usesLeft"), Decision.ConsentWindowUsesLeft);
			Context.Provenance->SetObjectField(TEXT("consentWindow"), Window);
		}
	}

	// The gate keeps the caller until the call ends. A call answered here (a local tool, a replayed receipt, a refusal)
	// never reaches the queue, so it ends here; one handed to StreamToolCall ends at its reply or its queue refusal.
	bool bHandedOver = false;
	ON_SCOPE_EXIT { if (!bHandedOver) { McpPrequeueGate::ForgetRequestPrincipal(Context.QueueRequestId); } };

	// Locally-handled tools (manage_tools) complete without queueing. This runs
	// after validation so a local tool is held to the same canonical contract.
	if (TryHandleLocalToolCall(
			Plan.ParentTool, Plan.Arguments, Id, ClientSocket, SessionId, CorsOrigin))
	{
		return;
	}

	// Handlers that still read the legacy 'subAction' field find the value here;
	// it is added after schema validation because it is not a declared property.
	//
	// Stamped UNCONDITIONALLY from the server-resolved action, never merged with
	// whatever the caller sent. Domain dispatchers are split on which field they
	// read — some take `action`, some `subAction` — so honouring a caller-supplied
	// `subAction` would let it steer a dispatcher away from the capability the gate
	// authorized. RejectReservedParams already refuses both control keys in params,
	// which is why this is a no-op today; it stays unconditional so the split can
	// never reopen if that check is ever relaxed.
	Plan.Arguments->SetStringField(TEXT("subAction"), Plan.LegacyAction);

	// Idempotency runs after the local-tool intercept (so configuration tools
	// never enter the ledger) and before dispatch (so a replay or duplicate never
	// reaches editor work). A fresh claim stashes its slot on the Context; the
	// completion funnel settles it. Engages only when a key was supplied.
	if (!Context.IdempotencyId.IsEmpty())
	{
		const FString PrincipalIdentity = GetSessionPrincipal(SessionId).Identity;
		// The assertions, the aggregate and select/omit are part of the call: a replay with others must not be served the
		// first receipt.
		const FString Fingerprint = McpCanonicalFingerprint(Plan.CapabilityId + McpExecuteContracts::FingerprintPart(ExecOptions) +
			McpExecuteAggregate::FingerprintPart(ExecOptions) + McpExecuteSelect::FingerprintPart(ExecOptions), Plan.Arguments);
		FString Slot;
		FString ReplayReceiptJson;
		const EMcpIdempotencyOutcome Outcome = FMcpIdempotencyLedger::Get().Begin(
			PrincipalIdentity, Plan.CapabilityId, Context.IdempotencyId, Fingerprint, Slot, ReplayReceiptJson);
		if (Outcome == EMcpIdempotencyOutcome::Replay)
		{
			TSharedPtr<FJsonObject> Recorded;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ReplayReceiptJson);
			if (FJsonSerializer::Deserialize(Reader, Recorded) && Recorded.IsValid())
			{
				// The recorded receipt describes the FIRST call, so its correlation
				// id names an exchange this client never made. Sent unchanged, a
				// client joining on correlationId saw a mismatch it could not tell
				// from a bug. The envelope names THIS call, `replayed` says why the
				// body is the earlier one, and `replayedFrom` keeps the original
				// joinable.
				FString RecordedCorrelation;
				if (Recorded->TryGetStringField(TEXT("correlationId"), RecordedCorrelation))
				{
					Recorded->SetStringField(TEXT("replayedFrom"), RecordedCorrelation);
				}
				Recorded->SetBoolField(TEXT("replayed"), true);
				Recorded->SetStringField(TEXT("correlationId"), Context.CorrelationId);
				SendReceipt(Recorded);
				return;
			}
			FMcpIdempotencyLedger::Get().Abandon(Slot);
		}
		else if (Outcome == EMcpIdempotencyOutcome::InFlight || Outcome == EMcpIdempotencyOutcome::Conflict)
		{
			const FString Detail = Outcome == EMcpIdempotencyOutcome::InFlight
				? TEXT("This idempotency key is already executing. Wait for the first call to finish and read its receipt; do not retry with the same key.")
				: TEXT("This idempotency key was already used with different parameters. Use a new idempotency key, or resend the original parameters to replay the recorded receipt.");
			SendReceipt(McpBuildErrorReceipt(
				Plan.CapabilityId, McpExecutionError(TEXT("IDEMPOTENCY_CONFLICT"), Detail, false), Context));
			return;
		}
		else if (Outcome == EMcpIdempotencyOutcome::First)
		{
			Context.IdempotencySlot = Slot;
		}
	}

	// Judged on the game thread: the requirements before the handler runs, the expectations when it answers.
	McpContracts::FOrigin Origin;
	Origin.Capability = Plan.CapabilityId;
	Origin.Tool = Plan.ParentTool;
	Origin.Action = Plan.LegacyAction;
	if (const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(Plan.CapabilityId))
	{
		Origin.bChangesLevel = Record->Effect == TEXT("write") || Record->Effect == TEXT("destructive");
	}
	bool bGenerateTest = true;
	Origin.bGenerateTest = !(ExecOptions.IsValid() && ExecOptions->TryGetBoolField(TEXT("generateTest"), bGenerateTest)) || bGenerateTest;
	McpContracts::Register(Context.QueueRequestId, McpExecuteContracts::Read(ExecOptions, TEXT("expect")),
		McpExecuteContracts::Read(ExecOptions, TEXT("require")), Origin);
	bHandedOver = true;
	StreamToolCall(
		Plan.ParentTool, Plan.DispatchAction, Plan.Arguments, Id, ClientSocket,
		SessionId, CorsOrigin, ProgressToken, Plan.CapabilityId, Plan.OutputSchema,
		Context);
}
