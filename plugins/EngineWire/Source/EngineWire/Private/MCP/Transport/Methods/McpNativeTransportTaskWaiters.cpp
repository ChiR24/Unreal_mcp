// McpNativeTransportTaskWaiters.cpp — questions about a task still working, held open until it ends.
//
// A 2025-11-25 tasks/result, and a manage_tools get_task_result sent with waitSeconds (for that long), wait in TaskWaiters
// as an SSE stream. The task's end (CompletePendingRequest's NoteDone, or a cancel) settles every waiter, with the call's
// own result or with what get_task_result answers; the keepalive thread pings each one so neither the client nor a proxy
// closes an idle stream, tells a get_task_result whose time is over how the task stands, and shutdown answers them with
// an error.

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "MCP/Tasks/McpTaskWire.h"

namespace
{
// What a held get_task_result answers: as the one answered at once does.
FString HeldAnswer(const FSSEConnection& Waiter, const TSharedPtr<FJsonObject>& Described)
{
	const FString Body = McpLocalToolReply(Waiter.JsonRpcId, Described);
	return Waiter.bModern ? McpModern::StampResponseBody(Body, TEXT("tools/call")) : Body;
}
}

void FMcpNativeTransport::ParkTaskQuestion(const FString& TaskId, const FString& Principal, const TSharedPtr<FJsonValue>& Id,
	FSocket* Socket, const FString& SessionId, const FString& Origin, double HoldSeconds)
{
	TSharedPtr<FSSEConnection> Waiter = MakeShared<FSSEConnection>();
	Waiter->Socket = Socket;
	Waiter->JsonRpcId = Id;
	Waiter->SessionId = SessionId;
	Waiter->Principal = Principal; // the task outlives the session, so its end is read with this, not the session's
	Waiter->StartTime = FPlatformTime::Seconds();
	Waiter->LastProgressTime = Waiter->StartTime;
	Waiter->AnswerBy = HoldSeconds > 0.0 ? Waiter->StartTime + HoldSeconds : 0.0;
	Waiter->bModern = McpModern::Current().bActive;
	// The implicit session of a 2026-07-28 call is never shown to its client.
	if (!SendSSEHeaders(Socket, Waiter->bModern ? FString() : SessionId, Origin))
	{
		CloseSocket(Waiter->Socket);
		return;
	}
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		TaskWaiters.Add(TaskId, Waiter);
	}
	// It may have ended between the caller's read and the park.
	SettleTaskWaiters(TaskId);
}

void FMcpNativeTransport::SettleTaskWaiters(const FString& TaskId)
{
	TArray<TSharedPtr<FSSEConnection>> Waiters;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		TaskWaiters.MultiFind(TaskId, Waiters);
		if (Waiters.Num() == 0)
		{
			return;
		}
	}
	FMcpTaskStore::FTask Task;
	// Every waiter was admitted for this task's own principal, kept on the waiter because the session may have ended.
	if (!TaskResults.Find(TaskId, Waiters[0]->Principal, Task) || !Task.IsTerminal())
	{
		return;
	}
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		Waiters = McpTaskWire::TakeWaiters(TaskWaiters, TaskId, MoveTemp(Waiters));
	}
	for (const TSharedPtr<FSSEConnection>& Waiter : Waiters)
	{
		const FString Body = Waiter->AnswerBy > 0.0 ? HeldAnswer(*Waiter, DescribeTask(TaskId, Waiter->Principal))
			: McpTaskWire::ResultBody(Waiter->JsonRpcId, TaskId, Task);
		FScopeLock WriteLock(&Waiter->WriteMutex);
		if (Waiter->Socket)
		{
			SendSSEFrame(Waiter->Socket, Body);
			CloseSocket(Waiter->Socket);
		}
	}
}

void FMcpNativeTransport::SweepTaskWaiters(bool bClose)
{
	const double Now = FPlatformTime::Seconds();
	const auto IsOver = [Now](const FSSEConnection& Waiter) { return Waiter.AnswerBy > 0.0 && Now >= Waiter.AnswerBy; };
	TArray<TPair<FString, TSharedPtr<FSSEConnection>>> Due;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry : TaskWaiters)
		{
			if (bClose || Now - Entry.Value->LastProgressTime >= 8.0 || IsOver(*Entry.Value))
			{
				Due.Add(Entry);
			}
		}
		if (bClose)
		{
			TaskWaiters.Empty();
		}
	}
	// An SSE comment keeps the stream (and a proxy's idle timer) alive; a waiter whose client is gone is dropped.
	static const FTCHARToUTF8 Ping(TEXT(": waiting for the task to end\n\n"));
	for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry : Due)
	{
		const FString Standing = !bClose && IsOver(*Entry.Value)
			? HeldAnswer(*Entry.Value, DescribeTask(Entry.Key, Entry.Value->Principal)) : FString();
		FScopeLock WriteLock(&Entry.Value->WriteMutex);
		if (!Entry.Value->Socket)
		{
			continue;
		}
		if (bClose)
		{
			SendSSEFrame(Entry.Value->Socket, FMcpJsonRpc::BuildError(Entry.Value->JsonRpcId, FMcpJsonRpc::ErrorInternalError,
				TEXT("Server shutting down. The task is kept: ask for its result again once the editor is back.")));
		}
		else if (!Standing.IsEmpty())
		{
			SendSSEFrame(Entry.Value->Socket, Standing);
		}
		else if (SendAllBytes(Entry.Value->Socket, reinterpret_cast<const uint8*>(Ping.Get()), Ping.Length()))
		{
			Entry.Value->LastProgressTime = Now;
			continue;
		}
		CloseSocket(Entry.Value->Socket);
	}
	if (!bClose)
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		for (auto It = TaskWaiters.CreateIterator(); It; ++It)
		{
			if (!It.Value()->Socket) It.RemoveCurrent();
		}
	}
}
