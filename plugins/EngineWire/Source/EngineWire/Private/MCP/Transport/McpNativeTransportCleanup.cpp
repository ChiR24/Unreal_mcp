#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "Core/Requests/McpInflightLedger.h"

// Lives beside the reclaim paths rather than in Sessions.cpp: it is only ever
// used to decide what may be recycled, and Sessions.cpp is at its line ceiling.
void FMcpNativeTransport::CollectSessionsWithLiveConnections(
	TSet<FString>& OutSessionIds, bool bNotificationStreams) const
{
	// Both collection mutexes are taken in SEQUENTIAL (non-nested) scopes:
	// Notification first, then SSE, matching the CloseSessionConnections
	// relative order. SessionMutex is deliberately NOT taken here — callers
	// gather this set before locking the session map, so the two never nest.
	const auto Collect = [&OutSessionIds](const auto& Streams)
	{
		for (const auto& [Key, Stream] : Streams)
		{
			if (Stream.IsValid() && !Stream->SessionId.IsEmpty())
			{
				OutSessionIds.Add(Stream->SessionId);
			}
		}
	};
	if (bNotificationStreams)
	{
		FScopeLock Lock(&NotificationStreamsMutex);
		Collect(NotificationStreams);
	}
	FScopeLock Lock(&SSEConnectionsMutex);
	Collect(SSEConnections);
}

void FMcpNativeTransport::CleanupStaleRequests()
{
	const double Now = FPlatformTime::Seconds();
	LastGameThreadHeartbeat.store(Now); // this pass runs on the GameThread

	// Clean up timed-out SSE connections. Live requests are kept fed by the
	// keepalive thread (SweepRequestProgress), whose written pings refresh
	// LastProgressTime, so the idle budget only runs out for a client that
	// stopped reading. A call already answered as still running has no client
	// left to feed; only its lifetime ends it, so its completion still lands. Work that registered a way to stop (a
	// package, a lighting build: UEngineWireSubsystem::RegisterAutomationRequestCancellation) owns its own end and
	// always answers, so past its answer the lifetime does not cut it off: an hour-long package was killed at 60 min.
	TMap<FString, double> Expired;
	TMap<FString, double> Overdue;
	TSet<FString> Cancelled; // by its client (notifications/cancelled): ended here, with no answer, as before
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		for (const auto& [RequestId, Conn] : SSEConnections)
		{
			if (!Conn.IsValid())
			{
				continue;
			}
			const double LastSeen = Conn->LastProgressTime > 0.0
				? Conn->LastProgressTime : Conn->StartTime;
			if (Conn->bCancelled.load())
			{
				Cancelled.Add(RequestId);
			}
			if (Now - Conn->StartTime > Conn->MaxLifetimeSeconds && Conn->bAnsweredRunning.load())
			{
				Overdue.Add(RequestId, Now - Conn->StartTime);
			}
			else if (Now - Conn->StartTime > Conn->MaxLifetimeSeconds
				|| (!Conn->bAnsweredRunning.load()
					&& (Now - LastSeen > Conn->TimeoutSeconds || Conn->bMarkedForRemoval.load())))
			{
				Expired.Add(RequestId, Now - Conn->StartTime); // how long the call has been open
			}
		}
	}
	// Asked outside the connection lock: the subsystem's queue lock is never taken inside it.
	for (const TPair<FString, double>& Entry : Overdue)
	{
		if (!Subsystem || !Subsystem->HasAutomationRequestCancellation(Entry.Key))
		{
			Expired.Add(Entry.Key, Entry.Value);
		}
	}

	// A TIMEOUT answer says what became of the call: "Request timed out" was sent for a call still running, which went
	// on to change the project, and its idempotency key was freed for a retry that ran it a second time.
	for (const TPair<FString, double>& Entry : Expired)
	{
		const FString& Id = Entry.Key;
		UE_LOG(LogMcpNativeTransport, Warning, TEXT("SSE request %s timed out after %.0f seconds"), *Id, Entry.Value);
		TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
		if (Subsystem && Subsystem->TryCancelWaitingAutomationRequest(Id))
		{
			Data->SetBoolField(TEXT("started"), false);
			CompletePendingRequest(Id, false, FString::Printf(
				TEXT("Timed out after %.0f s before Unreal started it: nothing ran, and it can be sent again."), Entry.Value), Data, TEXT("TIMEOUT"));
			continue;
		}
		const bool bRunning = FMcpInflightLedger::Get().IsOpen(Id);
		if (bRunning && !Overdue.Contains(Id) && !Cancelled.Contains(Id))
		{
			KeepRunningAsTask(Id);
			continue;
		}
		if (Subsystem)
		{
			Subsystem->CancelAutomationRequest(Id);
		}
		Data->SetBoolField(TEXT("started"), bRunning);
		Data->SetBoolField(TEXT("stillRunning"), bRunning);
		CompletePendingRequest(Id, false, bRunning
			? FString::Printf(TEXT("Stopped waiting after %.0f s while Unreal was still running it: it may still finish and change the project, and that result will not be reported. Check the project before sending it again."), Entry.Value)
			: FString::Printf(TEXT("Timed out after %.0f s; Unreal is not running it."), Entry.Value),
			Data, TEXT("TIMEOUT"));
	}

	// Clean up inactive sessions
	TArray<FString> ExpiredSessions;
	{
		FScopeLock Lock(&SessionMutex);
		for (const auto& [SessionId, LastActivity] : ActiveSessions)
		{
			if (Now - LastActivity > SessionTimeoutSeconds)
			{
				ExpiredSessions.Add(SessionId);
			}
		}
		for (const FString& SessionId : ExpiredSessions)
		{
			ForgetSessionLocked(SessionId);
			UE_LOG(LogMcpNativeTransport, Log,
				TEXT("Session expired after %.0f min inactivity (remaining: %d)"),
				SessionTimeoutSeconds / 60.0, ActiveSessions.Num());
		}
		for (auto It = ClientRateStates.CreateIterator(); It; ++It)
		{
			if (Now - It.Value().LastActivity >
				SessionRateWindowSeconds * 2.0)
			{
				It.RemoveCurrent();
			}
		}
	}
	if (ExpiredSessions.Num() > 0)
	{
		for (const FString& SessionId : ExpiredSessions)
		{
			CloseSessionConnections(SessionId);
		}
	}

	// Clean up notification streams: expired, orphaned sessions, keepalive
	{
		// 1. Snapshot stream IDs + session IDs under lock
		TArray<TPair<FString, FString>> StreamSessions;  // StreamId, SessionId
		TArray<FString> MarkedForRemoval;
		{
			FScopeLock Lock(&NotificationStreamsMutex);
			for (const auto& [StreamId, Stream] : NotificationStreams)
			{
				if (!Stream.IsValid())
				{
					continue;
				}
				if (Stream->bMarkedForRemoval.load()
					|| Now - Stream->StartTime > NotificationStreamTimeoutSeconds)
				{
					MarkedForRemoval.Add(StreamId);
				}
				else
				{
					StreamSessions.Emplace(StreamId, Stream->SessionId);
				}
			}
		}

		// 2. Check session validity (separate lock — no nesting)
		{
			FScopeLock Lock(&SessionMutex);
			for (const auto& [StreamId, SessionId] : StreamSessions)
			{
				if (!ActiveSessions.Contains(SessionId))
				{
					MarkedForRemoval.Add(StreamId);
				}
			}
		}

		// 3. Remove dead streams
		for (const FString& StreamId : MarkedForRemoval)
		{
			TSharedPtr<FNotificationStream> Stream;
			{
				FScopeLock Lock(&NotificationStreamsMutex);
				NotificationStreams.RemoveAndCopyValue(StreamId, Stream);
			}
			if (Stream.IsValid())
			{
				CloseNotificationStream(Stream);
				UE_LOG(LogMcpNativeTransport, Log,
					TEXT("Notification stream %s closed"), *StreamId);
			}
		}

		// Notification-stream keepalive is handled by the dedicated keepalive thread
		// (RunKeepaliveLoop / SweepNotificationKeepalives) so it keeps firing during
		// long GameThread stalls (recompile, PIE, modal dialog, blocking import).
		// This GameThread sweep now only reaps. See Start()/Shutdown().
	}
}

// The keepalive loop and the per-request progress sweep live in McpNativeTransportKeepalive.cpp.
