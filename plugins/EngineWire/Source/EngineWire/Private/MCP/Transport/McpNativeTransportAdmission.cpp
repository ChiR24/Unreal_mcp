// What a request passes before any method runs: the door it came through (the remote door answers sign-ins and holds
// /mcp to a Bearer token; the local door refuses what a tunnel or proxy forwarded without the token), its path, CORS.
// And the sessions it opens under their caps, with the remote apps' share of sessions and notification streams: half of
// each, so this machine's clients keep theirs.
#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/Transport/McpNativeSessionAdmission.h"

namespace
{
constexpr int32 MaxRemoteConnections = 16;
}

bool FMcpNativeTransport::ForgetSessionLocked(const FString& SessionId)
{
	SessionRateStates.Remove(SessionId);
	SessionPrincipals.Remove(SessionId);
	return ActiveSessions.Remove(SessionId) > 0;
}

FString FMcpNativeTransport::OpenSession(const FMcpCapabilityPrincipal& Caller, const FString& ClientRateKey,
	const FString& ImplicitId, FString& OutError)
{
	// An open implicit session takes no new slot: reusing it is a request on it, so it is active now.
	const auto ReuseLocked = [this, &ImplicitId, &Caller]()
	{
		double* LastActivity = ImplicitId.IsEmpty() ? nullptr : ActiveSessions.Find(ImplicitId);
		if (LastActivity)
		{
			*LastActivity = FPlatformTime::Seconds();
			SessionPrincipals.Add(ImplicitId, Caller);
		}
		return LastActivity != nullptr;
	};

	// Lock order: SessionMutex, released; then NotificationStreamsMutex and SSEConnectionsMutex one after the other
	// (CollectSessionsWithLiveConnections); then SessionMutex again, with neither of them held. No two are ever held
	// at once. The call admission number is read first: StreamToolCall lists a call in SSEConnections before it stamps
	// its session's LastCallSeq under SessionMutex, so a call the listing below missed carries a number above this one,
	// and admission treats its session as busy (refused, never replaced).
	uint64 CallsBefore = 0;
	{
		FScopeLock Lock(&SessionMutex);
		if (ReuseLocked())
		{
			return ImplicitId;
		}
		CallsBefore = CallAdmissions;
	}
	TSet<FString> Live;
	TSet<FString> Calls;
	CollectSessionsWithLiveConnections(Live);
	CollectSessionsWithLiveConnections(Calls, false);

	FString SessionId;
	FMcpSessionAdmissionDecision Decision;
	{
		FScopeLock Lock(&SessionMutex);
		if (ReuseLocked())
		{
			return ImplicitId;  // opened by a concurrent request meanwhile
		}
		const double Now = FPlatformTime::Seconds();
		TArray<FMcpSessionSlot> Slots;
		Slots.Reserve(ActiveSessions.Num());
		for (const TPair<FString, double>& Entry : ActiveSessions)
		{
			FMcpSessionSlot& Slot = Slots.AddDefaulted_GetRef();
			Slot.Id = Entry.Key;
			Slot.LastActivity = Entry.Value;
			if (const FSessionRateState* State = SessionRateStates.Find(Entry.Key))
			{
				Slot.InitializedAt = State->InitializationCompletedAt;
				Slot.LastCallSeq = State->LastCallSeq;
				Slot.bUsed = State->bHasClientActivity;
			}
			const FMcpCapabilityPrincipal* Principal = SessionPrincipals.Find(Entry.Key);
			Slot.bRemote = Principal && Principal->bRemote;
			Slot.Owner = Principal ? McpNativeCallOwner(*Principal) : FString();
			Slot.bCallInFlight = Calls.Contains(Entry.Key);
			Slot.bLive = Live.Contains(Entry.Key);
		}
		Decision = McpSessionAdmission::Decide(Slots, Caller.bRemote, McpNativeCallOwner(Caller), CallsBefore, Now);
		if (Decision.Result != EMcpSessionAdmission::Open)
		{
			OutError = Decision.Result == EMcpSessionAdmission::RemoteFull
				? TEXT("Remote session limit reached: the apps signed in from outside hold their share of sessions, and each of ")
					TEXT("this app's own has a call running. Retry shortly, or end a session with HTTP DELETE.")
				: TEXT("Native MCP session limit reached: every session is active or streaming. Close a session with HTTP DELETE "
					"and its Mcp-Session-Id, or retry shortly.");
			return FString();
		}
		if (!Decision.Replaced.IsEmpty())
		{
			ForgetSessionLocked(Decision.Replaced);
			UE_LOG(LogMcpNativeTransport, Log, TEXT("%s (remaining: %d)"), Decision.bRemoteShare
				? TEXT("Remote session ended at the remote apps' share") : TEXT("Session evicted at cap (idle slot reclaimed)"),
				ActiveSessions.Num());
		}
		SessionId = ImplicitId.IsEmpty() ? FGuid::NewGuid().ToString() : ImplicitId;
		ActiveSessions.Add(SessionId, Now);
		FSessionRateState State;
		State.ClientRateKey = ClientRateKey;
		// An implicit session has no initialize to answer: it is ready as it opens.
		State.InitializationCompletedAt = ImplicitId.IsEmpty() ? 0.0 : Now;
		SessionRateStates.Add(SessionId, State);
		SessionPrincipals.Add(SessionId, Caller);
	}
	if (!Decision.Replaced.IsEmpty())
	{
		CloseSessionConnections(Decision.Replaced);
	}
	return SessionId;
}

bool FMcpNativeTransport::RemoteStreamsFullLocked(const FNotificationStream& Opening) const
{
	int32 Remote = 0;
	for (const auto& [Id, Existing] : NotificationStreams)
	{
		Remote += Existing.IsValid() && Existing->bRemote && !Existing->bMarkedForRemoval.load() ? 1 : 0;
	}
	return Opening.bRemote && Remote >= MaxTotalNotificationStreams / 2;
}

bool FMcpNativeTransport::AdmitRequest(FSocket* ClientSocket, FParsedHttpRequest& HttpReq)
{
	const bool bRemote = McpRemoteDoor::IsRemoteRequest();
	FMcpRemoteReply Answer;
	if (bRemote ? McpRemoteAccess::Route(HttpReq, Answer)
		: McpRemoteAccess::RefuseOnLocalDoor(HttpReq, !HttpReq.CapabilityToken.IsEmpty(), Answer))
	{
		SendAndClose(ClientSocket, Answer.Status, Answer.ContentType, Answer.Body, Answer.Headers);
		return false;
	}

	// The local door serves /mcp only; the remote door let through only its MCP endpoints.
	if (!bRemote && HttpReq.Path != TEXT("/mcp"))
	{
		SendAndClose(ClientSocket, 404, TEXT("text/plain"), TEXT("Not Found"));
		return false;
	}

	// Browser access to the native MCP endpoint is only allowed when capability
	// tokens are enabled; non-browser local clients do not require CORS.
	if (HttpReq.Method == TEXT("OPTIONS"))
	{
		if (IsAllowedCorsOrigin(HttpReq.Origin))
		{
			SendAndClose(ClientSocket, 204, TEXT("text/plain"), FString(), {}, HttpReq.Origin);
		}
		else
		{
			SendAndClose(ClientSocket, 403, TEXT("text/plain"),
				TEXT("CORS preflight requires capability-token protection"), {}, HttpReq.Origin);
		}
		return false;
	}

	if (!HttpReq.Origin.IsEmpty() && !IsAllowedCorsOrigin(HttpReq.Origin))
	{
		SendAndClose(ClientSocket, 403, TEXT("text/plain"), TEXT("Invalid Origin"), {}, HttpReq.Origin);
		return false;
	}
	return true;
}

void FMcpNativeTransport::ServeRemote(FSocket* ClientSocket)
{
	// Counted in ActiveConnectionCount like a local connection, so Shutdown waits for it; a cap of its own keeps the
	// internet from taking every slot a local client needs.
	const int32 Count = ActiveConnectionCount.fetch_add(1);
	const int32 Remote = ActiveRemoteCount.fetch_add(1);
	if (bStopping.load() || Count >= MaxConcurrentConnections || Remote >= MaxRemoteConnections)
	{
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: a connection from the internet was answered 503: %s"),
			bStopping.load() ? TEXT("the editor is stopping") : Remote >= MaxRemoteConnections
			? TEXT("the remote apps' connections are all in use") : TEXT("every connection is in use"));
		SendAndClose(ClientSocket, 503, TEXT("text/plain"), TEXT("Service Unavailable"));
		ActiveRemoteCount.fetch_sub(1);
		ActiveConnectionCount.fetch_sub(1);
		return;
	}
	// On the server's own threads, as a local connection is: the engine's shared workers stay out of reach of anyone on
	// the internet holding connections open, and a long job on them cannot stall a remote app's calls.
	FMcpNativeTransport* Transport = this;
	IOPool.Run([Transport, ClientSocket]()
	{
		Transport->HandleConnection(ClientSocket, true);
		Transport->ActiveRemoteCount.fetch_sub(1);
		Transport->ActiveConnectionCount.fetch_sub(1);
	});
}
