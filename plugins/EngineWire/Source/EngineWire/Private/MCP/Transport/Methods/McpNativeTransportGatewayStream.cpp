// McpNativeTransportGatewayStream.cpp — shared SSE streaming + subsystem queue path

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Core/Security/McpPrequeueGate.h"
#include "MCP/Transport/McpNativeTransportTimeoutPolicy.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "Misc/ScopeExit.h"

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
	// The gate keeps the caller until the call ends, and a call this does not hand to the queue ends here: a closed
	// session, the per-session pending limit (TOO_MANY_PENDING_TOOL_CALLS), a client gone before its headers, a queue
	// refusal. Only the last two forgot it, so a client past its pending limit filled the gate's 512 places and every
	// later call, from any app, was refused AUTOMATION_QUEUE_FULL until the editor restarted.
	bool bHandedToQueue = false;
	ON_SCOPE_EXIT
	{
		if (!bHandedToQueue)
		{
			McpPrequeueGate::ForgetRequestPrincipal(RequestId);
		}
	};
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
	bool bPendingLimitReached = false;
	bool bSessionInvalid = false;
	{
		FScopeLock SessionLock(&SessionMutex);
		if (!ActiveSessions.Contains(SessionId))
		{
			bSessionInvalid = true;
		}
	}
	if (!bSessionInvalid)
	{
		Conn->Principal = GetSessionPrincipal(SessionId).Identity; // before the call is visible: a task may outlive its session
		FScopeLock ConnectionLock(&SSEConnectionsMutex);
		int32 SessionPendingCount = 0;
		for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry :
			 SSEConnections)
		{
			if (Entry.Value.IsValid() &&
				Entry.Value->SessionId == SessionId)
			{
				++SessionPendingCount;
			}
		}
		if (SSEConnections.Num() >= MaxPendingToolCalls ||
			SessionPendingCount >= MaxPendingToolCallsPerSession)
		{
			bPendingLimitReached = true;
		}
		else
		{
			SSEConnections.Add(RequestId, Conn);
		}
	}
	if (bSessionInvalid)
	{
		// Every exit that abandons the request must also release the ledger slot
		// claimed for it. The ledger evicts only COMPLETED entries, so a slot
		// left in-flight here is never reclaimed and that idempotency key
		// answers IDEMPOTENCY_CONFLICT for the rest of the process lifetime.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
		Conn->IdempotencySlot.Reset();
		SendSessionExpired(Id, ClientSocket, CorsOrigin);
		return;
	}
	if (bPendingLimitReached)
	{
		// Reached by a 5th concurrent keyed execute on one session
		// (MaxPendingToolCallsPerSession = 4). Refusing with 429 and keeping the
		// slot would wedge that key permanently for a call that never ran.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
		Conn->IdempotencySlot.Reset();
		TSharedPtr<FJsonObject> ToolResult =
			FMcpJsonRpc::BuildToolResult(
				false, TEXT("Native MCP pending tool-call limit reached"),
				nullptr, TEXT("TOO_MANY_PENDING_TOOL_CALLS"));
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
		UE_LOG(LogMcpNativeTransport, Warning,
			TEXT("Failed to send SSE headers for tool %s"), *ToolName);
		return;
	}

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
		bHandedToQueue = bQueued;
		if (!bQueued)
		{
			// No handler ran, so the consent grant the gate burned goes back, as the subsystem's reply funnel does for a
			// refusal it sends (EDITOR_BLOCKED says to send the same call again).
			McpPrequeueGate::RefundConsentForRequest(CapturedRequestId);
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
		CompletePendingRequest(
			CapturedRequestId, false,
			TEXT("Automation subsystem is unavailable"), nullptr,
			TEXT("NOT_AVAILABLE"));
	}
}
