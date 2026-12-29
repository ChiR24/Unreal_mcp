// McpNativeTransportTasks.cpp — the tasks methods of both protocol eras on the native /mcp transport.
//
// 2025-11-25 (a session client): tasks/get, tasks/result (held open until the task ends), tasks/list and tasks/cancel.
// 2026-07-28 tasks extension: tasks/get (with the result), tasks/cancel and tasks/update. A task is readable only by the
// principal that sent its call (FMcpTaskStore::Find), and both eras cancel the same way: a call still queued is dropped,
// running work that registered a way to stop (UEngineWireSubsystem::RegisterAutomationRequestCancellation: a package,
// a lighting build, a UBT run) is stopped, and a step that cannot be interrupted is never reported stopped.

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Core/Requests/McpInflightLedger.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "MCP/Tasks/McpTaskWire.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FString NotFound(const FString& TaskId)
{
	return FString::Printf(TEXT("Failed to retrieve task: no task %s is kept for this caller. Tasks are kept across editor ")
		TEXT("restarts: every one still working, and up to %d in all for each caller."), *TaskId, FMcpTaskStore::MaxKept);
}
}

FString FMcpNativeTransport::WorkOf(const FString& RequestId) const
{
	const bool bAfterPlay = McpPlaySession::RunsAfterPlay(RequestId);
	if (bAfterPlay && McpHandlerUtils::IsPlaySessionRunning())
	{
		return TEXT("playing (Play In Editor), and this call waits for that to end, as its options.afterPlay asks");
	}
	const FString Work = EngineWire::DescribeEditorWork(RequestId);
	if (!Work.IsEmpty())
	{
		return Work;
	}
	if (bAfterPlay && McpPlaySession::TheirsJustEnded())
	{
		return TEXT("no longer playing, and this call runs within 15 s: the user, whose Play it was, may start again at once");
	}
	// Between two turns of a call that answers later: a script or a change sent meanwhile waits for a running script to end.
	FString Open;
	double Seconds = 0.0;
	if (Subsystem && Subsystem->IsAutomationRequestWaiting(RequestId) && FMcpInflightLedger::Get().NewestWaiting(Open, Seconds))
	{
		return FString::Printf(TEXT("busy with %s, a call sent %.0f s ago that answers once it is done"), *Open, Seconds);
	}
	// The handler returned and its work goes on outside it: what it last reported.
	FScopeLock Lock(&SSEConnectionsMutex);
	const TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(RequestId);
	FString Reported = Found && Found->IsValid() ? (*Found)->LastProgressMessage : FString();
	// It is quoted inside a sentence of the caller's ("Still running after 40 s: <this>. Unreal keeps going").
	Reported.RemoveFromEnd(TEXT("."));
	return Reported;
}

FString FMcpNativeTransport::LiveTaskMessage(const FString& TaskId) const
{
	const FString Work = WorkOf(TaskId);
	return Subsystem && Subsystem->IsAutomationRequestWaiting(TaskId)
		? FString::Printf(TEXT("Queued: Unreal is %s"), Work.IsEmpty() ? TEXT("busy") : *Work)
		: Work;
}

EMcpTaskCancel FMcpNativeTransport::CancelTask(
	const FString& TaskId, const FString& Principal, bool bAlwaysEnd, FString& OutCancelId)
{
	FMcpTaskStore::FTask Task;
	if (!TaskResults.Find(TaskId, Principal, Task))
	{
		return EMcpTaskCancel::NotFound;
	}
	if (Task.IsTerminal())
	{
		return EMcpTaskCancel::Ended;
	}
	// Checked and dropped under one queue lock: true only when the call never starts.
	const bool bWaiting = Subsystem && Subsystem->TryCancelWaitingAutomationRequest(TaskId);
	// Accepted under the queue lock, where a running work passes its point of no return: "stopped" only while it can be.
	const bool bStoppable = bWaiting || (Subsystem && Subsystem->ClaimAutomationRequestCancellation(TaskId));
	if (!bStoppable && !bAlwaysEnd)
	{
		// The extension and get_task_result let a task stay working after a cancel: say so rather than call it cancelled.
		TaskResults.NoteCancelRequested(TaskId);
		return EMcpTaskCancel::Requested;
	}
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		const TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(TaskId);
		if (Found && Found->IsValid() && bStoppable)
		{
			// Nothing more is written to the client; the work's own reply, when it comes, is kept as what it did.
			(*Found)->bCancelled.store(true);
			OutCancelId = TaskId;
		}
	}
	const FString Message = bWaiting
		? FString(TEXT("Cancelled before it started: it was still waiting in the editor's queue."))
		: bStoppable
		? FString::Printf(TEXT("Cancelled: %s was stopped. get_task_result reads what it had done by then."), Task.Label.IsEmpty() ? TEXT("the work") : *Task.Label)
		: FString(TEXT("Cancelled, but the step that was running cannot be interrupted, so Unreal finishes it; what it did is ")
			TEXT("kept under manage_tools get_task_result."));
	TaskResults.NoteCancelled(TaskId, Message);
	SettleTaskWaiters(TaskId);
	return bStoppable ? EMcpTaskCancel::Stopped : EMcpTaskCancel::Requested;
}

bool FMcpNativeTransport::HandleTaskRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params,
	const TSharedPtr<FJsonValue>& Id, FSocket* Socket, const FString& SessionId, const FString& Origin, bool bSpec2025)
{
	if (!Method.StartsWith(TEXT("tasks/")))
	{
		return false;
	}
	const McpTaskWire::EEra Era = bSpec2025 ? McpTaskWire::EEra::Spec2025 : McpTaskWire::EEra::Extension;
	const FString Principal = McpNativeCallOwner(GetSessionPrincipal(SessionId));
	const auto Reply = [&](const FString& Body) { SendAndClose(Socket, 200, TEXT("application/json"), Body, {}, Origin); };
	const auto Invalid = [&](const FString& Message) { Reply(FMcpJsonRpc::BuildError(Id, FMcpJsonRpc::ErrorInvalidParams, Message)); };
	FString TaskId;
	if (Params.IsValid())
	{
		Params->TryGetStringField(TEXT("taskId"), TaskId);
	}

	if (bSpec2025 && Method == TEXT("tasks/list"))
	{
		if (Params.IsValid() && Params->HasField(TEXT("cursor")))
		{
			Invalid(TEXT("Invalid cursor: every task is listed on one page, so there is no cursor to continue from."));
			return true;
		}
		TArray<TSharedPtr<FJsonValue>> Tasks;
		for (const TPair<FString, FMcpTaskStore::FTask>& Entry : TaskResults.List(Principal))
		{
			Tasks.Add(MakeShared<FJsonValueObject>(McpTaskWire::TaskFields(Entry.Key, Entry.Value, Era,
				Entry.Value.IsTerminal() ? FString() : LiveTaskMessage(Entry.Key))));
		}
		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("tasks"), Tasks);
		Reply(FMcpJsonRpc::BuildResponse(Id, Result));
		return true;
	}
	const bool bKnown = Method == TEXT("tasks/get") || Method == TEXT("tasks/cancel")
		|| (bSpec2025 ? Method == TEXT("tasks/result") : Method == TEXT("tasks/update"));
	if (!bKnown)
	{
		Reply(FMcpJsonRpc::BuildError(Id, FMcpJsonRpc::ErrorMethodNotFound, FString::Printf(TEXT("Unknown method: %s"), *Method)));
		return true;
	}
	FMcpTaskStore::FTask Task;
	if (!TaskResults.Find(TaskId, Principal, Task))
	{
		Invalid(NotFound(TaskId));
		return true;
	}

	if (Method == TEXT("tasks/update"))
	{
		Invalid(FString::Printf(TEXT("Task %s is not waiting for input."), *TaskId));
		return true;
	}
	if (Method == TEXT("tasks/cancel"))
	{
		FString CancelId;
		const EMcpTaskCancel Outcome = CancelTask(TaskId, Principal, bSpec2025, CancelId);
		if (Outcome == EMcpTaskCancel::Ended && bSpec2025)
		{
			Invalid(FString::Printf(TEXT("Cannot cancel task: already in terminal status '%s'."), *McpTaskWire::StatusOf(Task, Era)));
			return true;
		}
		TaskResults.Find(TaskId, Principal, Task);
		TSharedPtr<FJsonObject> Ack = MakeShared<FJsonObject>();
		Reply(FMcpJsonRpc::BuildResponse(Id, bSpec2025 ? McpTaskWire::TaskFields(TaskId, Task, Era, LiveTaskMessage(TaskId)) : Ack));
		// Only after the answer: cancelling waits on the request queue's execution barrier, then runs the work's stop.
		if (!CancelId.IsEmpty() && Subsystem)
		{
			Subsystem->CancelAutomationRequest(CancelId);
		}
		return true;
	}
	if (Method == TEXT("tasks/get"))
	{
		const FString Live = Task.IsTerminal() ? FString() : LiveTaskMessage(TaskId);
		Reply(FMcpJsonRpc::BuildResponse(Id, bSpec2025
			? McpTaskWire::TaskFields(TaskId, Task, Era, Live) : McpTaskWire::ExtensionDetailed(TaskId, Task, Live)));
		return true;
	}

	// tasks/result: answered now for an ended task, otherwise held open (pinged by the keepalive thread) until it ends.
	if (Task.IsTerminal())
	{
		Reply(McpTaskWire::ResultBody(Id, TaskId, Task));
		return true;
	}
	ParkTaskQuestion(TaskId, Principal, Id, Socket, SessionId, Origin, 0.0);
	return true;
}

FString FMcpNativeTransport::AnswerAsTask(const FString& Body)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Result = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Root) || !Root.IsValid() ||
		!Root->TryGetObjectField(TEXT("result"), Result) || !Result)
	{
		return Body; // an error answer: the call was not taken, so no task was made
	}
	const FString TaskId = FGuid::NewGuid().ToString();
	TaskResults.NoteRunning(TaskId, McpModern::Current().Principal, TEXT("unreal"), FDateTime::UtcNow());
	const TSharedPtr<FJsonObject>* Structured = nullptr;
	TaskResults.NoteDone(TaskId, McpModern::Current().Principal, (*Result)->TryGetObjectField(TEXT("structuredContent"), Structured) && Structured
		? *Structured : *Result, *Result);
	FMcpTaskStore::FTask Task;
	TaskResults.Find(TaskId, McpModern::Current().Principal, Task);
	return FMcpJsonRpc::BuildResponse(Root->TryGetField(TEXT("id")),
		McpTaskWire::CreateTaskResult(TaskId, Task, McpTaskWire::EEra::Spec2025, FString()));
}
