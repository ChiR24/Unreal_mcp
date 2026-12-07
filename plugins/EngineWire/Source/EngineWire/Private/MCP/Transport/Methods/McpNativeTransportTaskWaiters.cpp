// McpNativeTransportTaskWaiters.cpp — 2025-11-25 tasks/result requests held open until their task ends.
//
// HandleTaskRequest parks a tasks/result for a task still working in TaskWaiters as an SSE stream. The task's end
// (CompletePendingRequest's NoteDone, or a cancel) settles every waiter with the call's own result; the keepalive thread
// pings each one so neither the client nor a proxy closes an idle stream, and shutdown answers them with an error.

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Tasks/McpTaskWire.h"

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
		FScopeLock WriteLock(&Waiter->WriteMutex);
		if (Waiter->Socket)
		{
			SendSSEFrame(Waiter->Socket, McpTaskWire::ResultBody(Waiter->JsonRpcId, TaskId, Task));
			CloseSocket(Waiter->Socket);
		}
	}
}

void FMcpNativeTransport::SweepTaskWaiters(bool bClose)
{
	const double Now = FPlatformTime::Seconds();
	TArray<TPair<FString, TSharedPtr<FSSEConnection>>> Due;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry : TaskWaiters)
		{
			if (bClose || Now - Entry.Value->LastProgressTime >= 8.0)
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
