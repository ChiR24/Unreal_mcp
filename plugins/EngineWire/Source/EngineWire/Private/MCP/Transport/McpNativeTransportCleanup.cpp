#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "Core/Requests/McpInflightLedger.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"

namespace
{
// The identity of a call's owner (McpNativeCallOwner) that came in through the remote door; empty for a caller on this
// machine.
FString RemoteIdentityOf(const FString& Owner)
{
	const FString Mark = McpRemoteCallOwnerMark();
	return Owner.StartsWith(Mark, ESearchCase::CaseSensitive) ? Owner.RightChop(Mark.Len()) : FString();
}
}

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
	TMap<FString, FString> RemoteTasks; // calls answered as tasks for apps signed in from outside: request id -> owner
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
			if (Conn->bAnsweredRunning.load() && !RemoteIdentityOf(Conn->Principal).IsEmpty())
			{
				RemoteTasks.Add(RequestId, Conn->Principal);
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
			// Cancelled while it still waited, after it was answered with its task: no work of its own will ever reply for it,
			// and it held its place among its session's open calls for an hour (four of them shut the session out).
			else if (Conn->bCancelled.load() && Conn->bAnsweredRunning.load() && !FMcpInflightLedger::Get().IsOpen(RequestId)) { Expired.Add(RequestId, Now - Conn->StartTime); }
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
		UE_CLOG(!Cancelled.Contains(Id), LogMcpNativeTransport, Warning, TEXT("SSE request %s timed out after %.0f seconds"), *Id, Entry.Value);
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
			: Cancelled.Contains(Id) ? FString(TEXT("Cancelled before Unreal started it: nothing ran."))
			: FString::Printf(TEXT("Timed out after %.0f s; Unreal is not running it."), Entry.Value),
			Data, !bRunning && Cancelled.Contains(Id) ? TEXT("CANCELLED") : TEXT("TIMEOUT"));
	}

	// Apps signed in from outside that may no longer act (McpRemoteAccess::Admits): signed out, or remote access, OAuth
	// sign-in or scoped tokens switched off since they came in. Their sessions end below with their streams and calls, and
	// a call of theirs kept running as a task is cancelled, so nothing goes on acting for them. Asked outside the session
	// lock: the remote access settings and sign-ins have locks of their own.
	TMap<FString, FString> RemoteOwners;  // call owner -> identity
	{
		FScopeLock Lock(&SessionMutex);
		for (const auto& [SessionId, Principal] : SessionPrincipals)
		{
			if (Principal.bRemote)
			{
				RemoteOwners.Add(McpNativeCallOwner(Principal), Principal.Identity);
			}
		}
	}
	for (const TPair<FString, FString>& Task : RemoteTasks)
	{
		RemoteOwners.Add(Task.Value, RemoteIdentityOf(Task.Value));
	}
	if (McpRemoteConfig::SettingsUnderTest())
	{
		RemoteOwners.Reset();  // a test switched remote access settings for a moment: it ends no app
	}
	TSet<FString> Refused;  // call owners
	const FMcpRemoteConfig RemoteConfig = RemoteOwners.IsEmpty() ? FMcpRemoteConfig() : McpRemoteConfig::Get();
	for (const TPair<FString, FString>& Owner : RemoteOwners)
	{
		if (!McpRemoteAccess::Admits(RemoteConfig, Owner.Value))
		{
			Refused.Add(Owner.Key);
		}
	}
	int32 TasksEnded = 0;
	for (const TPair<FString, FString>& Task : RemoteTasks)
	{
		FString CancelId;
		const EMcpTaskCancel Outcome = Refused.Contains(Task.Value)
			? CancelTask(Task.Key, Task.Value, true, CancelId) : EMcpTaskCancel::NotFound;
		// Counted once: a step that cannot be stopped finishes, its task cancelled already (Ended on later passes).
		TasksEnded += Outcome == EMcpTaskCancel::Stopped || Outcome == EMcpTaskCancel::Requested ? 1 : 0;
		if (!CancelId.IsEmpty() && Subsystem)
		{
			Subsystem->CancelAutomationRequest(CancelId);
		}
	}

	// Clean up inactive sessions, and those of apps that may no longer act
	TArray<FString> ExpiredSessions;
	TArray<FString> RefusedSessions;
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
		for (const auto& [SessionId, Principal] : SessionPrincipals)
		{
			if (Principal.bRemote && Refused.Contains(McpNativeCallOwner(Principal)))
			{
				RefusedSessions.Add(SessionId);  // its principal as it is now: one signed in again since is not refused
			}
		}
		for (const FString& SessionId : RefusedSessions)
		{
			ForgetSessionLocked(SessionId);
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
	for (const FString& SessionId : RefusedSessions)
	{
		CloseSessionConnections(SessionId);
	}
	if (RefusedSessions.Num() > 0 || TasksEnded > 0)
	{
		UE_LOG(LogMcpRemoteAccess, Log, TEXT("Ended %d session(s) and %d task(s) of apps that may no longer act from outside ")
			TEXT("(signed out, or remote access switched off): their open streams and calls closed with them."),
			RefusedSessions.Num(), TasksEnded);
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
