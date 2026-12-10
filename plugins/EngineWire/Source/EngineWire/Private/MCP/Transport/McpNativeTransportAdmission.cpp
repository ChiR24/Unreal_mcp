// What a request passes before any method runs: the door it came through (the remote door answers sign-ins and holds
// /mcp to a Bearer token; the local door refuses what a tunnel or proxy forwarded without the token), its path, CORS.
// And the remote apps' share of sessions and notification streams: half of each, so this machine's clients keep theirs.
#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "MCP/RemoteAccess/McpRemoteAccess.h"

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

bool FMcpNativeTransport::MakeRoomForRemoteSessionLocked(const TSet<FString>& SessionsWithCallsInFlight, FString& OutEnded)
{
	int32 RemoteSessions = 0;
	FString Oldest;
	double OldestActivity = TNumericLimits<double>::Max();
	for (const TPair<FString, double>& Entry : ActiveSessions)
	{
		const FMcpCapabilityPrincipal* Principal = SessionPrincipals.Find(Entry.Key);
		if (!Principal || !Principal->bRemote)
		{
			continue;
		}
		++RemoteSessions;
		if (!SessionsWithCallsInFlight.Contains(Entry.Key) && Entry.Value < OldestActivity)
		{
			Oldest = Entry.Key;
			OldestActivity = Entry.Value;
		}
	}
	if (RemoteSessions < MaxRemoteSessions)
	{
		return true;
	}
	if (Oldest.IsEmpty())
	{
		return false;
	}
	// A chat app opens a session per conversation and seldom ends one (and keeps a notification stream open on each):
	// its oldest makes room for its newest.
	ForgetSessionLocked(Oldest);
	OutEnded = Oldest;
	UE_LOG(LogMcpNativeTransport, Log, TEXT("Remote session ended at the remote apps' share (remaining: %d)"), ActiveSessions.Num());
	return true;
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
	FMcpNativeTransport* Transport = this;
	Async(EAsyncExecution::ThreadPool, [Transport, ClientSocket]()
	{
		Transport->HandleConnection(ClientSocket, true);
		Transport->ActiveRemoteCount.fetch_sub(1);
		Transport->ActiveConnectionCount.fetch_sub(1);
	});
}
