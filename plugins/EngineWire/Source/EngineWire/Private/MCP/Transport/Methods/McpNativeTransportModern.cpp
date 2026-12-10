// McpNativeTransportModern.cpp — MCP 2026-07-28 requests on the native /mcp transport.
//
// A modern request carries its protocol version and client capabilities in params._meta and mirrors its method and
// name into headers; there is no initialize and no Mcp-Session-Id. Each one is served on an implicit session per
// principal and door, so the rate limits, pending-call caps and principal checks of the session path apply unchanged.

#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "Misc/App.h"
#include "Misc/SecureHash.h"

void FMcpNativeTransport::HandleModernRequest(
	FSocket* ClientSocket, const FParsedHttpRequest& HttpReq, const FMcpJsonRpcRequest& Rpc,
	const FMcpCapabilityPrincipal& Caller)
{
	const auto Reply = [&](int32 Status, const FString& Body)
	{
		SendAndClose(ClientSocket, Status, TEXT("application/json"), Body, {}, HttpReq.Origin);
	};
	const McpModern::FMeta Meta = McpModern::ReadMeta(Rpc.Params);
	if (Meta.ProtocolVersion != McpModern::Version)
	{
		// Only the versions a request can name here, as the TypeScript SDK answers; initialize negotiates the rest.
		Reply(400, McpModern::UnsupportedVersionError(Rpc.Id, Meta.ProtocolVersion, {FString(McpModern::Version)}));
		return;
	}
	const FString Mismatch = McpModern::HeaderMismatch(
		HttpReq.ProtocolVersion, HttpReq.McpMethod, HttpReq.McpName, Rpc.Method, Rpc.Params, Meta.ProtocolVersion);
	if (!Mismatch.IsEmpty())
	{
		Reply(400, FMcpJsonRpc::BuildError(Rpc.Id, McpModern::ErrorHeaderMismatch, Mismatch));
		return;
	}
	if (Rpc.bIsNotification)
	{
		// This revision defines no client notification over HTTP: closing a call's stream is what cancels it.
		SendAndClose(ClientSocket, 202, TEXT("text/plain"), FString(), {}, HttpReq.Origin);
		return;
	}

	const FString SessionId = EnsureModernSession(Caller);
	// Everything below acts as this request's own principal on its implicit session.
	const FMcpNativeRequestScope RequestScope(Caller, SessionId);
	FString RateLimitError;
	int32 RetryAfter = 0;
	if (!ConsumeSessionRequestBudget(SessionId, Rpc.Method == TEXT("tools/call"), RateLimitError, &RetryAfter))
	{
		SendAndClose(ClientSocket, 429, TEXT("application/json"), FMcpJsonRpc::BuildRateLimitError(Rpc.Id, RateLimitError, RetryAfter),
			FMcpJsonRpc::RetryAfterHeader(RetryAfter), HttpReq.Origin);
		return;
	}

	McpModern::FCall Call;
	Call.bActive = true;
	Call.bTasks = Meta.bTasks;
	// An unattended editor (-unattended: a CI or benchmark run) never asks: nobody may be there to answer, and a client
	// whose hook declines would lose the step for good. The call is refused with describe's nextCall instead, as for a
	// client without forms, so a grant from describe still runs it.
	Call.bElicitationForm = Meta.bElicitationForm && !FApp::IsUnattended();
	Call.Method = Rpc.Method;
	const TSharedPtr<FJsonObject>* Responses = nullptr;
	if (Rpc.Params->TryGetObjectField(TEXT("inputResponses"), Responses) && Responses)
	{
		Call.InputResponses = *Responses;
	}
	Rpc.Params->TryGetStringField(TEXT("requestState"), Call.RequestState);
	const McpModern::FScope Scope(Call);

	if (Rpc.Method == TEXT("server/discover"))
	{
		Reply(200, HandleServerDiscover(Rpc.Id));
		return;
	}
	if (Rpc.Method == TEXT("tools/list"))
	{
		Reply(200, HandleToolsList(Rpc.Id, SessionId));
		return;
	}
	if (Rpc.Method == TEXT("tools/call"))
	{
		// Streams or answers on the socket itself, like the session path.
		HandleToolsCall(Rpc.Params, Rpc.Id, ClientSocket, SessionId, HttpReq.Origin);
		return;
	}
	if (Rpc.Method == TEXT("subscriptions/listen"))
	{
		// An answer that stays open: acknowledged first, then what changes (McpNativeTransportListen.cpp).
		HandleSubscriptionsListen(ClientSocket, HttpReq, Rpc, SessionId);
		return;
	}
	if (HandleTaskRequest(Rpc.Method, Rpc.Params, Rpc.Id, ClientSocket, SessionId, HttpReq.Origin, false))
	{
		return;
	}
	if (HandlePrimitiveMethod(Rpc.Method, Rpc.Params, Rpc.Id, ClientSocket, SessionId, HttpReq.Origin))
	{
		return;
	}
	// ping, logging/setLevel and initialize are gone in this revision, so they land here with any unknown method.
	Reply(404, FMcpJsonRpc::BuildError(Rpc.Id, FMcpJsonRpc::ErrorMethodNotFound,
		FString::Printf(TEXT("Unknown method: %s"), *Rpc.Method)));
}

FString FMcpNativeTransport::EnsureModernSession(const FMcpCapabilityPrincipal& Caller)
{
	// The id is internal and never sent; salted per editor run so no client can name it in Mcp-Session-Id. The door is
	// part of it: a scoped token sent both from this machine and through the remote door gets two sessions, so the
	// remote one counts in the remote apps' share and never acts as a local caller.
	static const FString Salt = FGuid::NewGuid().ToString();
	const FString SessionId = TEXT("modern-") + FMD5::HashAnsiString(
		*(Salt + (Caller.bRemote ? TEXT("remote\x1f") : TEXT("local\x1f")) + Caller.Identity));
	// ponytail: one implicit session per principal, so modern clients sharing a token share its rate and
	// pending-call limits; key it by clientInfo too if they need separate budgets.
	FScopeLock Lock(&SessionMutex);
	if (!ActiveSessions.Contains(SessionId))
	{
		const double Now = FPlatformTime::Seconds();
		ActiveSessions.Add(SessionId, Now);
		FSessionRateState RateState;
		RateState.ClientRateKey = SessionId;
		RateState.InitializationCompletedAt = Now;
		SessionRateStates.Add(SessionId, RateState);
	}
	// Every request, not only the first: the session is keyed by identity and kept the authority it was created
	// with, so a profile narrowed in the settings kept its old scopes here.
	SessionPrincipals.Add(SessionId, Caller);
	return SessionId;
}
