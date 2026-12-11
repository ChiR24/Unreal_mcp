#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Domains/Scripts/McpRecipeInduce.h"
#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Gateway/McpNativeGatewayExecuteReceiptBuild.h"
#include "MCP/Ledger/McpReceiptLedger.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "Misc/ScopeExit.h"

namespace
{
// ACTOR_NOT_FOUND from any handler said only "Actor not found" ("Bug1" beside Bug_01..Bug_10).
// A find by the same name answers with the labels it resembles (similar), so the refusal hands
// that call over.
void AddActorNotFoundGuidance(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments)
{
	FString Code, Name;
	if (!Receipt.IsValid() || !Arguments.IsValid() || !Receipt->TryGetStringField(TEXT("errorCode"), Code) ||
		Code != TEXT("ACTOR_NOT_FOUND") || !Arguments->TryGetStringField(TEXT("actorName"), Name) || Name.IsEmpty())
	{
		return;
	}
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("findBy"), TEXT("name"));
	Params->SetStringField(TEXT("name"), Name);
	TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
	Next->SetStringField(TEXT("operation"), TEXT("execute"));
	Next->SetStringField(TEXT("tool"), TEXT("control_actor"));
	Next->SetStringField(TEXT("action"), TEXT("find"));
	Next->SetObjectField(TEXT("params"), Params);
	Receipt->SetArrayField(TEXT("suggestions"), {MakeShared<FJsonValueString>(FString::Printf(
		TEXT("No actor in the world is labeled or named '%s'; control_actor find by name lists near labels under similar."), *Name))});
	Receipt->SetObjectField(TEXT("nextCall"), Next);
}

// What manage_tools get_task_result answers as the outcome of a call that answered "still running": the call's own
// reply as it would have answered, compacted like every reply (data without the repeats).
TSharedPtr<FJsonObject> McpTaskOutcome(
	bool bSuccess, const FString& Message, const FString& ErrorCode, const TSharedPtr<FJsonObject>& Reply)
{
	TSharedPtr<FJsonObject> Outcome = MakeShared<FJsonObject>();
	if (const TSharedPtr<FJsonObject> Shown = Reply.IsValid() ? McpJsonRpcReply::MakeCompactReply(Reply) : nullptr)
	{
		Outcome->Values = Shown->Values;
	}
	Outcome->RemoveField(TEXT("operation"));
	Outcome->SetBoolField(TEXT("success"), bSuccess);
	if (!Message.IsEmpty())
	{
		Outcome->SetStringField(TEXT("message"), Message);
	}
	if (!ErrorCode.IsEmpty())
	{
		Outcome->SetStringField(TEXT("errorCode"), ErrorCode);
	}
	return Outcome;
}

// A handler that refuses a call because another call settles it can name that call in its own reply:
// the Fab add turns a second import away while one runs and hands back the read that reports the first.
// Only an executable gateway call is passed on.
void AddHandlerNextCall(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Result)
{
	const TSharedPtr<FJsonObject>* Next = nullptr;
	const TSharedPtr<FJsonObject>* Params = nullptr;
	FString Operation, Tool, Action;
	if (!Receipt.IsValid() || !Result.IsValid() || !Result->TryGetObjectField(TEXT("nextCall"), Next) || Next == nullptr ||
		!(*Next)->TryGetStringField(TEXT("operation"), Operation) || Operation != TEXT("execute") ||
		!(*Next)->TryGetStringField(TEXT("tool"), Tool) || !(*Next)->TryGetStringField(TEXT("action"), Action) ||
		!(*Next)->TryGetObjectField(TEXT("params"), Params))
	{
		return;
	}
	Receipt->SetObjectField(TEXT("nextCall"), *Next);
}
}

bool FMcpNativeTransport::CompletePendingRequest(
	const FString& RequestId, bool bSuccess, const FString& Message,
	const TSharedPtr<FJsonObject>& Result, const FString& ErrorCode, TFunction<void(bool)> OnReached)
{
	// A request answered on the GameThread shows it alive: a handler that held it longer than the stall budget (a
	// Play session run, a long build) must not leave the heartbeat stale, or the client's next call, sent before the
	// cleanup pass next ticks, is refused as EDITOR_BLOCKED by an editor that is not blocked.
	if (IsInGameThread())
	{
		LastGameThreadHeartbeat.store(FPlatformTime::Seconds());
	}
	// Whether the reply reached the client, for OnReached: not when it ends here, else as the stream's write below tells.
	bool bWriteTells = false;
	ON_SCOPE_EXIT { if (OnReached && !bWriteTells) { OnReached(false); } };
	TSharedPtr<FSSEConnection> Conn;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(RequestId);
		if (!Found)
		{
			return false;
		}
		Conn = *Found;
		SSEConnections.Remove(RequestId);
		// Defensive reset: the async SendSSEProgressUpdate writer normally
		// clears this flag at the end of its lambda, but if the lambda is
		// never executed (e.g. Async() dispatch failure on a hot path) the
		// flag would otherwise block every subsequent progress write for
		// this RequestId.
		if (Conn.IsValid())
		{
			Conn->bProgressWritePending.store(false);
		}
	}

	if (!Conn.IsValid())
	{
		return true;  // Already cleaned up
	}

	// Late-response suppression: if this request was cancelled via
	// notifications/cancelled, do not deliver a result to the client. Close the
	// SSE socket so the stream ends cleanly; the subsystem's eventual completion
	// is intentionally dropped (the client already abandoned the request).
	// bCancelled is the race-safe primary signal: it is set by
	// HandleCancelledNotification under SSEConnectionsMutex (the lock we just
	// released after removing this conn), so whichever thread took that mutex
	// first wins deterministically. CancelledInternalRequestIds is consulted as
	// a secondary safeguard. The three marker structures are torn down here so
	// they never outlive the completed/cancelled request.
	bool bCancelled = Conn->bCancelled.load();
	{
		FScopeLock Lock(&CancelledRequestsMutex);
		// SSEConnectionsMutex is already released, so taking CancelledRequestsMutex
		// here preserves the documented lock order and avoids any double-free.
		if (CancelledInternalRequestIds.Contains(RequestId))
		{
			CancelledInternalRequestIds.Remove(RequestId);
			CancelledClientIdToInternal.Remove(Conn->ClientRequestIdKey);
			CancelledMarkerOrder.Remove(Conn->ClientRequestIdKey);
			bCancelled = true;
		}
	}
	Conn->bMarkedForRemoval.store(true);

	// A call already answered as a task keeps going below: its socket is closed, and the reply is kept as what the
	// cancelled work did (the task stays cancelled), its idempotency slot settled as a failure.
	if (bCancelled && !Conn->bAnsweredRunning.load())
	{
		// A claimed slot MUST be released on every exit, not just the one that
		// builds a receipt. The ledger only ever evicts completed entries, so an
		// orphaned in-flight slot is immortal: every later execute with that key
		// answers IDEMPOTENCY_CONFLICT for the life of the editor process.
		// Abandon (not Complete) is correct here - a cancelled call recorded
		// nothing, so the key must stay free for a genuine retry.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
		Conn->IdempotencySlot.Reset();

		FScopeLock WriteLock(&Conn->WriteMutex);
		CloseSocket(Conn->Socket);
		return true;
	}

	// Build final JSON-RPC result (cheap, no I/O)
	bool bReportedSuccess = bSuccess;
	FString ReportedMessage = Message;
	FString ReportedErrorCode = ErrorCode;
	TSharedPtr<FJsonObject> ReportedResult = Result;
	if (!Conn->CapabilityId.IsEmpty())
	{
		ReportedResult = McpBuildGatewayExecuteReceipt(
			Conn->CapabilityId, Conn->OutputSchema, McpReceiptContextOf(*Conn), bSuccess, Message, Result, ErrorCode);
		if (!bSuccess)
		{
			AddHandlerNextCall(ReportedResult, Result);
		}
		const TSharedPtr<FJsonObject>& CallParams = Conn->Params.IsValid() ? Conn->Params : Conn->Arguments;
		AddActorNotFoundGuidance(ReportedResult, CallParams);
		McpAssetNotFoundGuidance::Add(ReportedResult, CallParams);
		bReportedSuccess = McpReceiptSucceeded(ReportedResult);
		ReportedMessage = McpReceiptMessage(ReportedResult);
		ReportedErrorCode.Reset();
		ReportedResult->TryGetStringField(TEXT("errorCode"), ReportedErrorCode);
		// Before the idempotency ledger keeps the receipt, so a replay carries the entry of the call that ran.
		McpLedgerRecord(Conn->CapabilityId, Conn->Principal,
			Conn->Params.IsValid() ? Conn->Params : Conn->Arguments, bReportedSuccess ? TEXT("ok") : TEXT("error"), ReportedResult);
		McpSettleIdempotency(Conn->IdempotencySlot, bReportedSuccess, ReportedResult);
		McpLoopGuardNote(Conn->PageOwner, bReportedSuccess, ReportedErrorCode);
		McpRecipeInduce::Note(Conn->PageOwner, bReportedSuccess, ReportedResult); // what propose_recipe reads
	}
	else
	{
		// No capability id means no receipt was built, so there is nothing to
		// record - but a slot may still have been claimed upstream and would
		// otherwise leak exactly as the cancel path did.
		McpSettleIdempotency(Conn->IdempotencySlot, false, nullptr);
	}
	Conn->IdempotencySlot.Reset();
	// A reply kept as its task's result (the client holds the task's id) is read later or never: its restart notice waits
	// for the client's next live reply, and this one reports it not reached, even should it win the stream's write.
	if (OnReached && Conn->bAnsweredRunning.load()) { McpChangeJournal::DropRestartNotice(ReportedResult); }
	TSharedPtr<FJsonObject> ToolResult = FMcpJsonRpc::BuildToolResult(
		bReportedSuccess, ReportedMessage, ReportedResult, ReportedErrorCode);
	if (Conn->bModern) McpModern::StampResult(TEXT("tools/call"), ToolResult);
	if (Conn->bAnsweredRunning.load())
	{
		// The client was already told it was still running (AnswerStillRunning): the outcome is kept for
		// manage_tools get_task_result and the tasks extension's tasks/get, and logged.
		TaskResults.NoteDone(RequestId, Conn->Principal, McpTaskOutcome(bReportedSuccess, ReportedMessage, ReportedErrorCode, ReportedResult), ToolResult);
		UE_LOG(LogMcpNativeTransport, Log, TEXT("tools/call %s finished after its task answer (tool=%s, success=%s): %s"),
			*RequestId, *Conn->ToolName, bReportedSuccess ? TEXT("true") : TEXT("false"), *ReportedMessage.Left(400));
		// A tasks/result held open for it is answered off the game thread, like every other write here.
		PendingAsyncWrites.fetch_add(1);
		Async(EAsyncExecution::ThreadPool, [this, RequestId]() { SettleTaskWaiters(RequestId); PendingAsyncWrites.fetch_sub(1); });
	}
	FString ResponseBody = FMcpJsonRpc::BuildResponse(Conn->JsonRpcId, ToolResult);

	// Offload blocking write + close to thread pool so GameThread is not blocked
	FString CapturedRequestId = RequestId;
	FString CapturedToolName = Conn->ToolName;
	FString CapturedSessionId = Conn->SessionId;
	bool bCapturedSuccess = bReportedSuccess;
	bWriteTells = OnReached && !Conn->bAnsweredRunning.load() && McpChangeJournal::CarriesRestartNotice(ResponseBody); // else not reached
	PendingAsyncWrites.fetch_add(1);

	Async(EAsyncExecution::ThreadPool,
		[this, Conn, ResponseBody = MoveTemp(ResponseBody),
		 CapturedRequestId, CapturedToolName, CapturedSessionId, bCapturedSuccess, OnReached, bWriteTells]()
	{
		bool bWroteResponse = false;
		ON_SCOPE_EXIT { if (OnReached && bWriteTells) { AsyncTask(ENamedThreads::GameThread, [OnReached, bWroteResponse]() { OnReached(bWroteResponse); }); } };
		{
			FScopeLock WriteLock(&Conn->WriteMutex);
			if (!Conn->Socket)
			{
				PendingAsyncWrites.fetch_sub(1);
				return;  // Already cleaned up by Shutdown, or by the answer that the call goes on as a task
			}

			// Inline SSE write — we already hold WriteMutex
			bWroteResponse = SendSSEFrame(Conn->Socket, ResponseBody);

			CloseSocket(Conn->Socket);
		}
		if (bWroteResponse)
		{
			TouchSession(CapturedSessionId);
		}

		UE_LOG(LogMcpNativeTransport, Log,
			TEXT("tools/call completed: %s (tool=%s, success=%s)"),
			*CapturedRequestId, *CapturedToolName,
			bCapturedSuccess ? TEXT("true") : TEXT("false"));

		PendingAsyncWrites.fetch_sub(1);
	});

	return true;
}

void FMcpNativeTransport::SendSSEProgressUpdate(
	const FString& RequestId, float Percent, const FString& Message)
{
	TSharedPtr<FSSEConnection> Conn;
	FString CapturedSessionId;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(RequestId);
		if (!Found || !Found->IsValid() || (*Found)->bMarkedForRemoval.load())
		{
			return;
		}
		Conn = *Found;
		// Progress never goes backwards: the cleanup heartbeat reports 0, and a
		// client that saw 60% earlier must not be told the call regressed.
		Percent = FMath::Max(Percent, Conn->LastProgressPercent);
		Conn->LastProgressPercent = Percent;
		if (!Message.IsEmpty())
		{
			Conn->LastProgressMessage = Message;
		}
		// A call answered "still running" has no stream left: manage_tools get_task_result reads the progress kept above.
		if (!Conn->Socket || Conn->bAnsweredRunning.load())
		{
			return;
		}
		CapturedSessionId = Conn->SessionId;
		bool bExpected = false;
		if (!Conn->bProgressWritePending.compare_exchange_strong(
				bExpected, true))
		{
			return;
		}
	}

	// Build progress JSON before offloading (cheap, no I/O). Echo the client's
	// own progressToken when present so it can correlate the notification to its
	// request; otherwise fall back to the internal request id (preserves the
	// prior behavior for token-less clients).
	TSharedPtr<FJsonValue> Token = (Conn->bHasProgressToken && Conn->ProgressToken.IsValid())
		? Conn->ProgressToken
		: MakeShared<FJsonValueString>(RequestId);
	FString ProgressJson = FMcpJsonRpc::BuildProgressNotification(
		Token, Percent, 100.0f, Message);

	FString CapturedRequestId = RequestId;
	PendingAsyncWrites.fetch_add(1);

	Async(EAsyncExecution::ThreadPool,
		[this, Conn, ProgressJson = MoveTemp(ProgressJson), CapturedRequestId,
		 CapturedSessionId]()
	{
		// Guard: if transport is shutting down, bail out
		if (bStopping.load())
		{
			Conn->bProgressWritePending.store(false);
			PendingAsyncWrites.fetch_sub(1);
			return;
		}

		if (WriteSSEEvent(*Conn, ProgressJson))
		{
			// Progress is activity for the IDLE budget only. StartTime stays at
			// creation: it anchors MaxLifetimeSeconds, and resetting it here let
			// the cleanup heartbeat (which comes through this same path) push
			// the ceiling out forever, so a handler that never answered was
			// never expired.
			{
				FScopeLock Lock(&SSEConnectionsMutex);
				Conn->LastProgressTime = FPlatformTime::Seconds();
			}
			// Touch session so long-running tool calls don't expire the session
			TouchSession(CapturedSessionId);
		}
		else
		{
			UE_LOG(LogMcpNativeTransport, Warning,
				TEXT("SSE write failed for request %s — marking for removal"),
				*CapturedRequestId);
			Conn->bMarkedForRemoval.store(true);
		}

		Conn->bProgressWritePending.store(false);
		PendingAsyncWrites.fetch_sub(1);
	});
}
