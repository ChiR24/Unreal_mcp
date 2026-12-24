// McpNativeTransportGatewayStream.cpp — shared SSE streaming + subsystem queue path

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Domains/Play/McpPlaySession.h"
#include "MCP/Transport/McpNativeTransportTimeoutPolicy.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/Transport/McpNativeSessionAdmission.h"

void FMcpNativeTransport::StreamToolCall(
	const FString& ToolName, const FString& DispatchAction,
	const TSharedPtr<FJsonObject>& Arguments, const TSharedPtr<FJsonValue>& Id,
	FSocket* ClientSocket, const FString& SessionId, const FString& CorsOrigin,
	const TSharedPtr<FJsonValue>& ProgressToken, const FString& CapabilityId,
	const TSharedPtr<FJsonObject>& OutputSchema, const FMcpReceiptContext& Context)
{
	// Minted by the caller before the pre-queue gate ran, so the consent burn it
	// recorded is keyed to the same id the response funnel will settle on.
	const FString RequestId = Context.QueueRequestId.IsEmpty()
		? FGuid::NewGuid().ToString()
		: Context.QueueRequestId;
	TSharedPtr<FSSEConnection> Conn = MakeShared<FSSEConnection>();
	Conn->Socket = ClientSocket;
	Conn->JsonRpcId = Id;
	Conn->ClientRequestIdKey = McpCanonicalizeRequestId(Id);
	Conn->ProgressToken = ProgressToken;
	Conn->bHasProgressToken = ProgressToken.IsValid();
	Conn->StartTime = FPlatformTime::Seconds();
	const UEngineWireSettings* Settings =
		GetDefault<UEngineWireSettings>();
	Conn->TimeoutSeconds =
		McpNativeTransportTimeoutPolicy::ResolveToolCallTimeoutSeconds(
			ToolName, Arguments,
			Settings ? Settings->MaxMovieRenderTimeoutMs : 3600000,
			Settings ? Settings->MaxMovieRenderCancellationWaitMs : 30000);
	Conn->ToolName = ToolName;
	Conn->SessionId = SessionId;
	Conn->CapabilityId = CapabilityId;
	Conn->CorrelationId = Context.CorrelationId;
	Conn->RequestId = Context.RequestId;
	Conn->IdempotencyId = Context.IdempotencyId;
	Conn->IdempotencySlot = Context.IdempotencySlot;
	Conn->RequestStartSeconds = Context.StartTimeSeconds;
	Conn->OutputSchema = OutputSchema;
	Conn->Arguments = Arguments;
	Conn->GatewayWarnings = Context.GatewayWarnings;
	Conn->Provenance = Context.Provenance;
	Conn->bModern = McpModern::Current().bActive;
	Conn->bTasks = McpModern::Current().bTasks;
	Conn->PageOwner = Context.PageOwner;
	Conn->Aggregate = Context.Aggregate;
	Conn->Shape = Context.Shape;
	Conn->Params = Context.Params;
	// A call that ends before it is queued never reaches a handler: what the gate kept for it (its caller, a consent grant
	// it spent) is released as for a queue refusal.
	const auto EndUnqueued = [&RequestId]()
	{
		McpPrequeueGate::RefundConsentForRequest(RequestId);
		McpPrequeueGate::ForgetRequestPrincipal(RequestId);
	};
	const FMcpCapabilityPrincipal Caller = GetSessionPrincipal(SessionId);
	Conn->Principal = McpNativeCallOwner(Caller); // before the call is visible: a task may outlive its session
	Conn->Client = Caller.Client;
	Conn->CallerPathPrefixes = Caller.AllowedPathPrefixes;
	// Every local 2026-07-28 client of one token is on the same implicit session, so a session's share would be the share
	// of them all: five clients had four calls between them. The overall limit holds them; a remote app keeps its share.
	const bool bSharedSession = Conn->bModern && !Caller.bRemote;
	EMcpCallAdmission Admission = EMcpCallAdmission::Admit;
	{
		const FString RemoteMark = McpRemoteCallOwnerMark();
		const bool bRemoteCaller = Conn->Principal.StartsWith(RemoteMark, ESearchCase::CaseSensitive);
		FScopeLock ConnectionLock(&SSEConnectionsMutex);
		int32 OpenCount = 0;
		int32 SessionPendingCount = 0;
		int32 RemotePendingCount = 0;
		for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry : SSEConnections)
		{
			const bool bRemoteCall = Entry.Value.IsValid() && Entry.Value->Principal.StartsWith(RemoteMark, ESearchCase::CaseSensitive);
			// One that waits for Play to end was answered with its task: sixteen of them kept even the stop of that Play out.
			// A remote app's still count, within its share of the places.
			if (!bRemoteCall && McpPlaySession::RunsAfterPlay(Entry.Key))
			{
				continue;
			}
			++OpenCount;
			SessionPendingCount += Entry.Value.IsValid() && Entry.Value->SessionId == SessionId ? 1 : 0;
			RemotePendingCount += bRemoteCall ? 1 : 0;
		}
		Admission = McpSessionAdmission::AdmitCall(OpenCount, bSharedSession ? 0 : SessionPendingCount, RemotePendingCount, bRemoteCaller,
			MaxPendingToolCalls, MaxPendingToolCallsPerSession);
		if (Admission == EMcpCallAdmission::Admit)
		{
			SSEConnections.Add(RequestId, Conn);
		}
	}
	const bool bPendingLimitReached = Admission != EMcpCallAdmission::Admit;
	// Listed above first, then admitted on its session here: OpenSession reads CallAdmissions before it lists the open
	// calls, so a session that admits this call is either seen busy there (never replaced) or already ended, and then
	// the call is refused below before anything is queued.
	bool bSessionInvalid = false;
	if (!bPendingLimitReached)
	{
		FScopeLock SessionLock(&SessionMutex);
		FSessionRateState* State = ActiveSessions.Contains(SessionId) ? SessionRateStates.Find(SessionId) : nullptr;
		if (State)
		{
			State->LastCallSeq = ++CallAdmissions;
		}
		bSessionInvalid = State == nullptr;
	}
	if (bSessionInvalid)
	{
		// A close that took the call off the list first (its session's) owns the socket and has closed it.
		bool bOwned = false;
		{
			FScopeLock ConnectionLock(&SSEConnectionsMutex);
			bOwned = SSEConnections.Remove(RequestId) > 0;
		}
		// Every exit that abandons the request must also release the ledger slot
		// claimed for it. The ledger evicts only COMPLETED entries, so a slot
		// left in-flight here is never reclaimed and that idempotency key
		// answers IDEMPOTENCY_CONFLICT for the rest of the process lifetime.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
		Conn->IdempotencySlot.Reset();
		EndUnqueued();
		if (bOwned)
		{
			SendSessionExpired(Id, ClientSocket, CorsOrigin);
		}
		return;
	}
	if (bPendingLimitReached)
	{
		// Reached by a 5th concurrent keyed execute on one session
		// (MaxPendingToolCallsPerSession = 4). Refusing with 429 and keeping the
		// slot would wedge that key permanently for a call that never ran.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
		Conn->IdempotencySlot.Reset();
		EndUnqueued();
		TSharedPtr<FJsonObject> ToolResult = FMcpJsonRpc::BuildToolResult(false, Admission == EMcpCallAdmission::RemoteFull
			? TEXT("Native MCP pending tool-call limit reached: the apps signed in from outside hold their half of the editor's ")
				TEXT("pending calls. Retry when one of them ends.")
			: TEXT("Not run: too many calls are open at once. Send this call again once one of them has answered."), nullptr, TEXT("TOO_MANY_PENDING_TOOL_CALLS"));
		const FString Body = FMcpJsonRpc::BuildResponse(Id, ToolResult);
		SendAndClose(
			ClientSocket, 429, TEXT("application/json"), Body, {}, CorsOrigin);
		return;
	}

	bool bHeadersSent = false;
	{
		FScopeLock WriteLock(&Conn->WriteMutex);
		if (Conn->Socket)
		{
			// The implicit session of a 2026-07-28 call is never shown to its client.
			bHeadersSent = SendSSEHeaders(
				Conn->Socket, Conn->bModern ? FString() : SessionId, CorsOrigin);
			if (!bHeadersSent)
			{
				CloseSocket(Conn->Socket);
			}
		}
	}
	if (!bHeadersSent)
	{
		{
			FScopeLock Lock(&SSEConnectionsMutex);
			SSEConnections.Remove(RequestId);
		}
		// The client closed its socket after POSTing. Nothing was dispatched, so
		// the slot must go back rather than pin the key forever.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
		Conn->IdempotencySlot.Reset();
		EndUnqueued();
		UE_LOG(LogMcpNativeTransport, Warning,
			TEXT("Failed to send SSE headers for tool %s"), *ToolName);
		return;
	}
	McpRemoteDoor::NoteStreamed(RequestId);

	// Log the capability being dispatched, not just the parent tool. A silent
	// editor death leaves only this line behind, and "tool=control_editor" is
	// twenty different actions — useless for attributing a crash. Operation,
	// tool and action are the three fields that identify the leaf.
	FString CallDetail = DispatchAction;
	if (Arguments.IsValid())
	{
		FString Op, InnerTool, InnerAction;
		Arguments->TryGetStringField(TEXT("operation"), Op);
		Arguments->TryGetStringField(TEXT("tool"), InnerTool);
		Arguments->TryGetStringField(TEXT("action"), InnerAction);
		// The native surface does not always carry operation/tool (ToolName is
		// already logged separately), so build the tightest label the payload
		// supports rather than padding absent fields with '?'.
		if (!InnerTool.IsEmpty() && !InnerAction.IsEmpty())
		{
			CallDetail = InnerTool + TEXT(".") + InnerAction;
		}
		else if (!InnerAction.IsEmpty())
		{
			CallDetail = InnerAction;
		}
		if (!Op.IsEmpty())
		{
			CallDetail = Op + TEXT(" ") + CallDetail;
		}
	}
	UE_LOG(LogMcpNativeTransport, Log,
		TEXT("tools/call: %s [%s] (RequestId=%s)"),
		*ToolName, *CallDetail, *RequestId);

	// A client that asked for a task (2025-11-25 params.task) gets its handle before the call is queued, so even a call
	// that ends at once, or is refused by the queue, answers as the task it asked for.
	if (McpModern::Current().bCreateTask)
	{
		AnswerStillRunning(RequestId, true);
	}

	TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem(Subsystem);
	FString CapturedRequestId = RequestId;
	FString CapturedDispatchAction = DispatchAction;
	TSharedPtr<FJsonObject> CapturedArguments = Arguments;

	if (WeakSubsystem.IsValid())
	{
		bool bSessionActive = false;
		EAutomationQueueRejection QueueRejection =
			EAutomationQueueRejection::None;
		const bool bQueued = QueueAutomationRequestForSession(
			SessionId, CapturedRequestId, CapturedDispatchAction,
			CapturedArguments, bSessionActive, QueueRejection,
			Context.ExpectedRevisions);
		if (!bQueued)
		{
			// No handler ran, so the consent grant the gate burned goes back, as the subsystem's reply funnel does for a
			// refusal it sends (EDITOR_BLOCKED says to send the same call again).
			McpPrequeueGate::RefundConsentForRequest(CapturedRequestId);
			McpPrequeueGate::ForgetRequestPrincipal(CapturedRequestId); // answered below, never queued: the call ends
		}
		if (!bSessionActive)
		{
			CompletePendingRequest(
				CapturedRequestId, false,
				McpSessionExpiredMessage, nullptr,
				TEXT("INVALID_SESSION"));
		}
		else if (!bQueued)
		{
			// Mirror the WebSocket surface's per-code refusal
			// (SendAutomationRejection): every queue rejection answers with one
			// typed response and never entered the queue.
			FString ErrorCode;
			FString RefusalMessage;
			UEngineWireSubsystem::DescribeQueueRejection(QueueRejection, ErrorCode, RefusalMessage);
			CompletePendingRequest(
				CapturedRequestId, false, RefusalMessage, nullptr,
				ErrorCode);
		}
	}
	else
	{
		McpPrequeueGate::ForgetRequestPrincipal(CapturedRequestId);
		CompletePendingRequest(
			CapturedRequestId, false,
			TEXT("Automation subsystem is unavailable"), nullptr,
			TEXT("NOT_AVAILABLE"));
	}
}
