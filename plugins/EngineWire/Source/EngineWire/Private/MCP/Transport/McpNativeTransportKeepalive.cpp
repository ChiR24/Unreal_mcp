#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/RemoteAccess/McpRemoteDoor.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "MCP/Tasks/McpTaskWire.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/Viewport/McpScreenshotResample.h" // McpShaderWaitMaxSeconds

// ─── Keepalive Loop (dedicated thread) ──────────────────────────────────────
//
// Everything here runs on its own thread, never the game thread, so it keeps going while a handler, a modal or
// the engine (a delete, a shader compile, an import) holds the game thread for minutes. The notification-stream
// keepalive used to run from the game-thread cleanup pass, and a long stall let the client's stream idle out.

namespace
{
// A call still open this long answers with what Unreal is doing instead of timing out: clients commonly give a
// call 30 s and cut it off then, progress or not. Above McpShaderWaitMaxSeconds, so a capture that waits out its
// shaders still answers with its own result.
// ponytail: one fixed limit for every client; take it from the client (or a setting) when one allows longer calls.
constexpr double AnswerRunningAfterSeconds = 27.0;
static_assert(AnswerRunningAfterSeconds >= McpShaderWaitMaxSeconds + 2.0, "a shader-waiting capture must answer first");
// The longest an open call goes without hearing from the editor.
constexpr double PingSeconds = 8.0;

// A notification stream's client sends nothing after its request, so its socket turning readable means the client
// closed its side or reset the connection. Writes alone do not show it: a client that shut only its sending side takes
// every keepalive, and through the built-in tunnel a visitor's leave reaches the remote door as just that (the relay's
// end shuts the write side of the door connection).
bool StreamClientLeft(FNotificationStream& Stream)
{
	FScopeLock Lock(&Stream.WriteMutex);
	if (!Stream.Socket)
	{
		return true;
	}
	if (!Stream.Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::Zero()))
	{
		return false;
	}
	uint8 Byte = 0;
	int32 Read = 0;
	// False at the end of the stream and on a reset; true with the byte left in place when the client did send one.
	return !Stream.Socket->Recv(&Byte, 1, Read, ESocketReceiveFlags::Peek);
}
}

void FMcpNativeTransport::RunKeepaliveLoop()
{
	// A one-second tick: the call answer has to land between its limit and the client's. StopEvent is triggered by
	// Stop(), waking us immediately on shutdown.
	static constexpr uint32 TickMs = 1000;
	while (!bStopping.load())
	{
		if (StopEvent)
		{
			StopEvent->Wait(TickMs);
		}
		else
		{
			FPlatformProcess::Sleep(TickMs / 1000.0f);
		}
		if (bStopping.load())
		{
			break;
		}
		SweepNotificationKeepalives();
		SweepChangeNotifications();
		SweepRequestProgress();
		SweepTaskWaiters();
		if (RemoteDoor)
		{
			RemoteDoor->Sync();  // opens, moves or closes the remote door as the remote access settings say now
		}
	}
}

void FMcpNativeTransport::SweepNotificationKeepalives()
{
	const double Now = FPlatformTime::Seconds();

	// Snapshot living streams under the map lock, then check and write outside it — both take each stream's
	// WriteMutex, so the two locks are never nested.
	TArray<TSharedPtr<FNotificationStream>> AliveSnapshot;
	{
		FScopeLock Lock(&NotificationStreamsMutex);
		for (auto& [StreamId, Stream] : NotificationStreams)
		{
			if (Stream.IsValid() && !Stream->bMarkedForRemoval.load() && Stream->bReady.load())
			{
				AliveSnapshot.Add(Stream);
			}
		}
	}

	// Every tick a stream whose client left ends (cleanup closes it); the others get their keepalive when it is due.
	for (const auto& Stream : AliveSnapshot)
	{
		if (StreamClientLeft(*Stream))
		{
			Stream->bMarkedForRemoval.store(true);
		}
		else if (Now - Stream->LastKeepaliveTime < KeepaliveIntervalSeconds)
		{
			continue;
		}
		else if (!WriteNotificationKeepalive(*Stream))
		{
			Stream->bMarkedForRemoval.store(true);
		}
		else
		{
			Stream->LastKeepaliveTime = Now;
			TouchSession(Stream->SessionId);
		}
	}
}

void FMcpNativeTransport::SweepRequestProgress()
{
	const double Now = FPlatformTime::Seconds();
	const bool bPlaying = McpHandlerUtils::IsPlaySessionRunning();
	TArray<FString> Ping;
	TArray<FString> Answer;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		for (const auto& [RequestId, Conn] : SSEConnections)
		{
			if (!Conn.IsValid() || Conn->bMarkedForRemoval.load() || Conn->bCancelled.load()
				|| Conn->bAnsweredRunning.load())
			{
				continue;
			}
			// One that waits for Play to end may wait long: its caller goes on with other work at once. With no Play it runs soon.
			if (Now - Conn->StartTime >= (bPlaying && McpPlaySession::RunsAfterPlay(RequestId) ? 1.0 : AnswerRunningAfterSeconds))
			{
				Answer.Add(RequestId);
			}
			else if (Now - FMath::Max(Conn->LastProgressTime, Conn->StartTime) >= PingSeconds)
			{
				Ping.Add(RequestId);
			}
		}
	}
	// Sent outside the lock: both take SSEConnectionsMutex. A ping that is written counts as activity for the
	// idle budget, exactly as the game-thread heartbeat it replaces did; a client that stopped reading fails the
	// write and is reaped.
	for (const FString& RequestId : Ping)
	{
		const FString Work = WorkOf(RequestId);
		SendSSEProgressUpdate(RequestId, 0.0f, Work.IsEmpty() ? TEXT("still working") : Work);
	}
	for (const FString& RequestId : Answer)
	{
		AnswerStillRunning(RequestId);
	}
}

void FMcpNativeTransport::AnswerStillRunning(const FString& RequestId, bool bCreate)
{
	TSharedPtr<FSSEConnection> Conn;
	float Percent = 0.0f;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		const TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(RequestId);
		if (!Found || !Found->IsValid() || (*Found)->bMarkedForRemoval.load() || (*Found)->bCancelled.load()
			|| (*Found)->bAnsweredRunning.exchange(true))
		{
			return;
		}
		Conn = *Found;
		Percent = Conn->LastProgressPercent;
	}

	// Kept (on disk too) before the answer goes out, so a get_task_result or tasks/get sent the moment it arrives finds
	// the task, and an editor that closes after this answer reports the task lost instead of unknown.
	const double Elapsed = FPlatformTime::Seconds() - Conn->StartTime;
	const FDateTime Now = FDateTime::UtcNow();
	TaskResults.NoteRunning(RequestId, Conn->Principal,
		Conn->CapabilityId.IsEmpty() ? Conn->ToolName : Conn->CapabilityId, Now - FTimespan::FromSeconds(Elapsed));
	const bool bWaiting = Subsystem && Subsystem->IsAutomationRequestWaiting(RequestId);
	const FString Work = WorkOf(RequestId);
	const FString Message = bWaiting
		? FString::Printf(TEXT("Queued for %.0f s and not started: Unreal is %s. It runs by itself once the editor is free; do not send it again. Read its result with manage_tools get_task_result taskId %s (waitSeconds 25 answers the moment it ends), or stop it with manage_tools cancel_task."),
			Elapsed, Work.IsEmpty() ? TEXT("busy") : *Work, *RequestId)
		: FString::Printf(TEXT("Still running after %.0f s: %s. Unreal keeps going; this answer does not stop it. Read its result with manage_tools get_task_result taskId %s (waitSeconds 25 answers the moment it ends) instead of sending this call again, or stop it with manage_tools cancel_task."),
			Elapsed, Work.IsEmpty() ? TEXT("Unreal is still working on it") : *Work, *RequestId);

	// A success receipt whose task is still running (the receipt algebra's own long-call shape); the idempotency
	// slot stays claimed until the work completes and CompletePendingRequest settles it.
	TSharedPtr<FJsonObject> Task = MakeShared<FJsonObject>();
	Task->SetStringField(TEXT("taskId"), RequestId);
	Task->SetStringField(TEXT("state"), bWaiting ? TEXT("queued") : TEXT("running"));
	if (Percent > 0.0f)
	{
		Task->SetNumberField(TEXT("progress"), FMath::Min(Percent, 100.0f) / 100.0f);
	}
	TSharedPtr<FJsonObject> Raw = MakeShared<FJsonObject>();
	Raw->SetObjectField(TEXT("task"), Task);
	TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("message"), Message);
	TSharedPtr<FJsonObject> Result = Data;
	if (!Conn->CapabilityId.IsEmpty())
	{
		Result = McpBuildSuccessReceipt(Conn->CapabilityId, Data, McpReceiptContextOf(*Conn), Raw, Message);
	}
	TSharedPtr<FJsonObject> ToolResult = FMcpJsonRpc::BuildToolResult(true, Message, Result, FString());
	if (Conn->bModern)
	{
		McpModern::StampResult(TEXT("tools/call"), ToolResult);
	}
	// A client with a tasks protocol gets a task handle in place of the result and polls for it: the extension's
	// (resultType "task") at the time limit, or 2025-11-25's ({ task }) at once when it asked for one.
	FMcpTaskStore::FTask Kept;
	TaskResults.Find(RequestId, Conn->Principal, Kept);
	const FString Live = bWaiting ? FString::Printf(TEXT("Queued: Unreal is %s"), Work.IsEmpty() ? TEXT("busy") : *Work) : Work;
	const FString Body = FMcpJsonRpc::BuildResponse(Conn->JsonRpcId, bCreate
		? McpTaskWire::CreateTaskResult(RequestId, Kept, McpTaskWire::EEra::Spec2025, Live)
		: Conn->bTasks ? McpTaskWire::CreateTaskResult(RequestId, Kept, McpTaskWire::EEra::Extension, Live) : ToolResult);
	{
		FScopeLock WriteLock(&Conn->WriteMutex);
		if (Conn->Socket)
		{
			SendSSEFrame(Conn->Socket, Body);
			CloseSocket(Conn->Socket);
		}
	}
	TouchSession(Conn->SessionId);
	UE_LOG(LogMcpNativeTransport, Log, TEXT("tools/call %s answered %s while %s after %.0f s (tool=%s): %s"),
		*RequestId, bCreate ? TEXT("with a task") : TEXT("early"), bWaiting ? TEXT("queued") : TEXT("running"), Elapsed,
		*Conn->ToolName, *Work);
}

void FMcpNativeTransport::KeepRunningAsTask(const FString& RequestId)
{
	TSharedPtr<FSSEConnection> Conn;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		const TSharedPtr<FSSEConnection>* Found = SSEConnections.Find(RequestId);
		if (!Found || !Found->IsValid() || (*Found)->bCancelled.load() || (*Found)->bAnsweredRunning.exchange(true))
		{
			return;
		}
		Conn = *Found;
	}
	const double Elapsed = FPlatformTime::Seconds() - Conn->StartTime;
	TaskResults.NoteRunning(RequestId, Conn->Principal, Conn->CapabilityId.IsEmpty() ? Conn->ToolName : Conn->CapabilityId,
		FDateTime::UtcNow() - FTimespan::FromSeconds(Elapsed));
	{
		FScopeLock WriteLock(&Conn->WriteMutex);
		CloseSocket(Conn->Socket);
	}
	UE_LOG(LogMcpNativeTransport, Log, TEXT("tools/call %s kept as a task after %.0f s: its client stopped reading while Unreal runs it (tool=%s)"),
		*RequestId, Elapsed, *Conn->ToolName);
}
