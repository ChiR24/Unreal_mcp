#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Protocol/McpJsonRpcReplyFields.h"
#include "MCP/Protocol/McpModernRequest.h"

FString McpLocalToolReply(const TSharedPtr<FJsonValue>& Id, const TSharedPtr<FJsonObject>& Result)
{
	bool bSuccess = false;
	FString Message = TEXT("OK");
	FString ErrorCode;
	if (Result.IsValid() && (!Result->TryGetBoolField(TEXT("success"), bSuccess) || !bSuccess))
	{
		Result->TryGetStringField(TEXT("error"), Message);
		Result->TryGetStringField(TEXT("errorCode"), ErrorCode);
	}
	return FMcpJsonRpc::BuildResponse(Id, FMcpJsonRpc::BuildToolResult(bSuccess, Message, Result, ErrorCode));
}

// As get_task_result's contract names it.
static const TCHAR* TaskState(const FMcpTaskStore::FTask& Task, bool bWaiting)
{
	return Task.Status == EMcpTaskStatus::Cancelled ? TEXT("cancelled") : Task.Status == EMcpTaskStatus::Failed ? TEXT("lost")
		: Task.IsTerminal() ? TEXT("done") : bWaiting ? TEXT("queued") : TEXT("running");
}

bool FMcpNativeTransport::TryHandleLocalToolCall(
	const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments,
	const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket,
	const FString& SessionId, const FString& CorsOrigin)
{
	if (ToolName != TEXT("manage_tools"))
	{
		return false;
	}

	FString Action;
	Arguments->TryGetStringField(TEXT("action"), Action);
	{
		FScopeLock SessionLock(&SessionMutex);
		if (!ActiveSessions.Contains(SessionId))
		{
			SendSessionExpired(Id, ClientSocket, CorsOrigin);
			return true;
		}
	}
	// HandleAction runs outside the session lock so it cannot stall other
	// sessions' ValidateSession / rate-limit / progress writes. The
	// FMcpDynamicToolManager protects its own state with StateMutex, and
	// the TOCTOU window (session expiring between check and HandleAction)
	// is bounded: a session-closing teardown will not affect a completed
	// manage_tools response.
	TSharedPtr<FJsonObject> Result;
	FString CancelId;
	if (Action == TEXT("get_task_result") || Action == TEXT("cancel_task") || Action == TEXT("list_tasks"))
	{
		FString TaskId;
		if (Action != TEXT("list_tasks")) Arguments->TryGetStringField(TEXT("taskId"), TaskId);
		const FString Principal = McpNativeCallOwner(GetSessionPrincipal(SessionId));
		// waitSeconds: the answer comes when the task ends, that long after at the latest. Answered at once, 66 of 148 such
		// questions found the task still open, and the next one came a minute later.
		double HoldSeconds = 0.0;
		Arguments->TryGetNumberField(TEXT("waitSeconds"), HoldSeconds);
		FMcpTaskStore::FTask Task;
		if (HoldSeconds > 0.0 && !McpModern::Current().bCreateTask && TaskResults.Find(TaskId, Principal, Task) && !Task.IsTerminal())
		{
			ParkTaskQuestion(TaskId, Principal, Id, ClientSocket, SessionId, CorsOrigin, FMath::Min(HoldSeconds, 25.0));
			return true;
		}
		Result = DescribeTask(TaskId, Principal, Action == TEXT("cancel_task") ? &CancelId : nullptr);
	}
	else
	{
		const FMcpCapabilityPrincipal Caller = GetSessionPrincipal(SessionId);
		Result = ToolManager.HandleAction(Action, Arguments, &Caller);
	}

	SendAndClose(
		ClientSocket, 200, TEXT("application/json"), McpLocalToolReply(Id, Result), {}, CorsOrigin);
	// Only after the answer: cancelling waits on the request queue's execution barrier, then runs the work's stop.
	if (!CancelId.IsEmpty() && Subsystem)
	{
		Subsystem->CancelAutomationRequest(CancelId);
	}
	return true;
}

TSharedPtr<FJsonObject> FMcpNativeTransport::DescribeTask(const FString& TaskId, const FString& Principal, FString* OutCancelId)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	// No id: the caller's own, newest first. A session that had lost one (its context cut short) had no way to its result.
	if (TaskId.IsEmpty() && !OutCancelId)
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		int32 Open = 0;
		for (const TPair<FString, FMcpTaskStore::FTask>& Each : TaskResults.List(Principal))
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("taskId"), Each.Key);
			Row->SetStringField(TEXT("capability"), Each.Value.Label);
			Row->SetStringField(TEXT("state"), TaskState(Each.Value, Subsystem && Subsystem->IsAutomationRequestWaiting(Each.Key)));
			Row->SetNumberField(TEXT("secondsAgo"), FMath::RoundToDouble((FDateTime::UtcNow() - Each.Value.CreatedAt).GetTotalSeconds()));
			Open += Each.Value.IsTerminal() ? 0 : 1;
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		Out->SetBoolField(TEXT("success"), true);
		Out->SetStringField(TEXT("message"), FString::Printf(TEXT("%d task(s) of yours are kept; %d still working."), Rows.Num(), Open));
		Out->SetArrayField(TEXT("tasks"), Rows);
		return Out;
	}
	FMcpTaskStore::FTask Task;
	if (!TaskResults.Find(TaskId, Principal, Task))
	{
		Out->SetBoolField(TEXT("success"), false);
		Out->SetStringField(TEXT("errorCode"), TEXT("TASK_NOT_FOUND"));
		Out->SetStringField(TEXT("error"), FString::Printf(
			TEXT("No task %s: only a call that answered with a task is kept, across editor restarts: every one still working, and up to %d in all for each caller. get_task_result without taskId lists yours."),
			*TaskId, FMcpTaskStore::MaxKept));
		return Out;
	}
	// cancel_task: stops what can stop and says plainly when the running step cannot be interrupted.
	FString Said;
	if (OutCancelId)
	{
		const EMcpTaskCancel Cancel = CancelTask(TaskId, Principal, false, *OutCancelId);
		Said = Cancel == EMcpTaskCancel::Ended ? FString::Printf(TEXT("Task %s had already ended; nothing was cancelled."), *TaskId)
			: Cancel == EMcpTaskCancel::Requested ? FString::Printf(TEXT("Task %s cannot be stopped now: the step it is running cannot be interrupted, so it runs to the end. Read its result with get_task_result."), *TaskId)
			: FString();
		TaskResults.Find(TaskId, Principal, Task);
	}
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("taskId"), TaskId);
	if (!Task.Label.IsEmpty())
	{
		Out->SetStringField(TEXT("capability"), Task.Label);
	}
	if (Task.Outcome.IsValid())
	{
		// The finished call's own ledger block, where every reply holds one (FMcpJsonRpc::BuildToolResult moves it to _meta).
		if (const TSharedPtr<FJsonObject> Ledger = McpHandlerUtils::GetObjectFieldOrNull(Task.Outcome, TEXT("ledger"))) Out->SetObjectField(TEXT("ledger"), Ledger);
		Out->SetObjectField(TEXT("outcome"), McpJsonRpcReplyFields::Without(Task.Outcome, TEXT("ledger")));
	}
	if (Task.IsTerminal())
	{
		Out->SetStringField(TEXT("state"), TaskState(Task, false));
		Out->SetStringField(TEXT("message"), !Said.IsEmpty() ? Said : !Task.StatusMessage.IsEmpty()
			? FString::Printf(TEXT("Task %s: %s"), *TaskId, *Task.StatusMessage) : FString::Printf(TEXT("Task %s is done."), *TaskId));
		return Out;
	}
	float Percent = 0.0f;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		const TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(TaskId);
		if (Found && Found->IsValid())
		{
			Percent = (*Found)->LastProgressPercent;
		}
	}
	const bool bWaiting = Subsystem && Subsystem->IsAutomationRequestWaiting(TaskId);
	Out->SetStringField(TEXT("state"), TaskState(Task, bWaiting));
	if (Percent > 0.0f)
	{
		Out->SetNumberField(TEXT("progress"), FMath::Min(Percent, 100.0f) / 100.0f);
	}
	Out->SetBoolField(TEXT("cancelRequested"), Task.bCancelRequested);
	FString Work = LiveTaskMessage(TaskId);
	Work.RemoveFromStart(TEXT("Queued: ")); // the sentence says it
	Out->SetStringField(TEXT("message"), !Said.IsEmpty() ? Said : FString::Printf(TEXT("Task %s is %s %.0f s%s%s."), *TaskId,
		bWaiting ? TEXT("queued for") : TEXT("still running after"), (FDateTime::UtcNow() - Task.CreatedAt).GetTotalSeconds(),
		Work.IsEmpty() ? TEXT("") : TEXT(": "), *Work));
	return Out;
}
