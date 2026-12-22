#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "MCP/Execute/McpNativeGatewayAuthorization.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/Transport/McpNativeTransportHttpBody.h"

void FMcpNativeTransport::HandleConnection(FSocket* ClientSocket, bool bRemote)
{
	// Everything this thread does for the request knows which door it came through (McpRemoteDoor::IsRemoteRequest).
	McpRemoteDoor::FScope DoorScope(bRemote);
	FParsedHttpRequest HttpReq;
	if (!ReadHttpRequest(ClientSocket, HttpReq))
	{
		// A request whose line was read (a body cut short, a bad header) is logged like any other; a connection that sent
		// no request line stays the idle one it is. The path is the part before '?', its connect code redacted.
		if (!HttpReq.Method.IsEmpty()) McpRemoteDoor::NoteRequest(HttpReq);
		SendAndClose(ClientSocket, 400, TEXT("text/plain"), TEXT("Bad Request"));
		return;
	}
	McpRemoteDoor::NoteRequest(HttpReq);
	if (!AdmitRequest(ClientSocket, HttpReq))
	{
		return;
	}

	// The principal this request acts as, resolved once: its session is checked against it, a session it opens is bound
	// to it, and everything it does is authorized and dispatched as it (FMcpNativeRequestScope).
	FMcpCapabilityPrincipal Caller = McpResolveNativePrincipal(HttpReq.CapabilityToken);
	Caller.Client = McpClientLabel(HttpReq);

	// Capability token validation (mirrors McpConnectionManager logic)
	{
		const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
		const bool bTokenRequired = Settings && Settings->bRequireCapabilityToken;
		// A token that was PRESENTED is always resolved, even when none is
		// required: otherwise an unresolvable token bound a zero-scope principal
		// to an accepted session and every later request failed as a scope error.
		if (Settings && (bTokenRequired || !HttpReq.CapabilityToken.IsEmpty()))
		{
			// Route through the store so auto-generation and token-file persistence
			// are handled consistently and the effective token is fail-closed.
			// The capability token belongs to the local door: the remote door never
			// takes it, so a remote caller is held only to its own principal.
			const FString EffectiveToken = bRemote ? FString() : McpCapabilityTokenStore::ResolveEffectiveToken(Settings);

			// Empty client token is rejected outright; the remaining comparison
			// is constant-time so a timing oracle cannot leak how much of the
			// token matched. The legacy compare is a compat input only — the
			// resolver scans every configured candidate, also in constant time,
			// so a scoped token authenticates here with narrower authority.
			// CRITICAL: EffectiveToken.IsEmpty() is checked FIRST so an empty
			// store (e.g. write-failed) rejects before empty-vs-empty could pass.
			const bool bLegacyTokenMatch = !bRemote &&
				McpConstantTimeTokenEquals(HttpReq.CapabilityToken, EffectiveToken);
			McpRemoteDoor::NoteCaller(Caller);
			// The local door needs its capability token to exist (fail closed); the remote door needs an authenticated
			// remote principal, so an editor without a capability token still serves signed-in apps.
			if ((!bRemote && EffectiveToken.IsEmpty()) || HttpReq.CapabilityToken.IsEmpty() || !Caller.bAuthenticated)
			{
				UE_LOG(LogMcpNativeTransport, Warning, TEXT("Capability token mismatch - rejecting connection"));
				SendAndClose(ClientSocket, 401, TEXT("application/json"), FMcpJsonRpc::BuildError(MakeShared<FJsonValueNull>(), FMcpJsonRpc::ErrorInvalidRequest, TEXT("Invalid capability token")), {}, HttpReq.Origin);
				return;
			}
			// Warn ONCE per process: HandleConnection runs for EVERY HTTP request
			// (each SSE poll included), so a per-call warning buried the log under
			// hundreds of identical lines. This is a standing configuration fact.
			static FThreadSafeCounter DeprecatedTokenWarned;
			if (bLegacyTokenMatch && Caller.bDeprecated && DeprecatedTokenWarned.Increment() == 1)
			{
				UE_LOG(LogMcpNativeTransport, Warning,
					TEXT("Native /mcp authenticated with the deprecated all-or-nothing "
					     "capability token; migrate to a scoped token. "
					     "(repeat occurrences suppressed)"));
			}
		}
	}

	// A token swap on an established session is refused before the session is
	// used for anything, so one token can never initialize and another act, and
	// a session opened through one door is never used through the other.
	if (!HttpReq.SessionId.IsEmpty()
		&& !VerifySessionPrincipal(HttpReq.SessionId, Caller))
	{
		UE_LOG(LogMcpNativeTransport, Warning, TEXT("Session principal mismatch - rejecting request"));
		SendAndClose(ClientSocket, 401, TEXT("application/json"), FMcpJsonRpc::BuildError(MakeShared<FJsonValueNull>(), FMcpJsonRpc::ErrorInvalidRequest, TEXT("Capability token does not match this session")), {}, HttpReq.Origin);
		return;
	}
	const FMcpNativeRequestScope RequestScope(Caller, HttpReq.SessionId);

	// ── DELETE /mcp — session termination ──
	if (HttpReq.Method == TEXT("DELETE"))
	{
		FString SessionError;
		ESessionValidationResult SessionStatus = ValidateSession(HttpReq.SessionId, Caller, SessionError);
		if (SessionStatus != ESessionValidationResult::Valid)
		{
			SendAndClose(ClientSocket, GetSessionValidationStatusCode(SessionStatus),
				TEXT("text/plain"), SessionError, {}, HttpReq.Origin);
			return;
		}

		if (!HttpReq.SessionId.IsEmpty())
		{
			{
				FScopeLock Lock(&SessionMutex);
				if (ForgetSessionLocked(HttpReq.SessionId))
				{
					UE_LOG(LogMcpNativeTransport, Log,
						TEXT("Session terminated by client (remaining: %d)"),
						ActiveSessions.Num());
				}
			}
			CloseSessionConnections(HttpReq.SessionId);
		}
		SendAndClose(ClientSocket, 200, TEXT("text/plain"), FString(), {}, HttpReq.Origin);
		return;
	}

	// ── GET /mcp — persistent SSE notification stream ──
	if (HttpReq.Method == TEXT("GET"))
	{
		if (!HttpReq.Accept.Contains(TEXT("text/event-stream")))
		{
			SendAndClose(ClientSocket, 406, TEXT("text/plain"),
				TEXT("Not Acceptable: requires Accept: text/event-stream"), {}, HttpReq.Origin);
			return;
		}
		FString SessionError;
		ESessionValidationResult SessionStatus = ValidateSession(HttpReq.SessionId, Caller, SessionError);
		if (SessionStatus != ESessionValidationResult::Valid)
		{
			SendAndClose(ClientSocket, GetSessionValidationStatusCode(SessionStatus),
				TEXT("text/plain"), SessionError, {}, HttpReq.Origin);
			return;
		}
		if (!GuardProtocolVersionHeader(ClientSocket, HttpReq, nullptr, false)) return;
		HandleGetMcp(ClientSocket, HttpReq.SessionId, HttpReq.Origin);
		return;  // Socket parked — no close here
	}

	// ── POST /mcp — JSON-RPC ──
	if (HttpReq.Method != TEXT("POST"))
	{
		SendAndClose(ClientSocket, 405, TEXT("text/plain"), TEXT("Method Not Allowed"), {}, HttpReq.Origin);
		return;
	}

	// A page on another site can make a browser POST here without asking first only as a form or as text/plain, never
	// as JSON. The Origin and Host checks stop a browser that says where it comes from; this stops one that does not
	// (an old browser's form post, an Origin a proxy or an extension took off). Every MCP client sends this header.
	if (!McpHttpBody::IsJsonContentType(HttpReq.ContentType))
	{
		SendAndClose(ClientSocket, 415, TEXT("text/plain"),
			TEXT("Unsupported Media Type: POST /mcp takes a JSON-RPC body with Content-Type: application/json"), {}, HttpReq.Origin);
		return;
	}

	FMcpJsonRpcRequest Rpc = FMcpJsonRpc::ParseRequest(HttpReq.Body);
	if (!Rpc.bValid)
	{
		int32 ErrorCode = (Rpc.ErrorType == EMcpJsonRpcError::ParseError)
			? FMcpJsonRpc::ErrorParseError
			: FMcpJsonRpc::ErrorInvalidRequest;
		// Echo id for InvalidRequest if available; null for ParseError per JSON-RPC 2.0
		TSharedPtr<FJsonValue> ErrorId = (Rpc.ErrorType == EMcpJsonRpcError::ParseError)
			? MakeShared<FJsonValueNull>()
			: (Rpc.Id.IsValid() ? Rpc.Id : MakeShared<FJsonValueNull>());
		FString ErrorBody = FMcpJsonRpc::BuildError(ErrorId, ErrorCode,
			(Rpc.ErrorType == EMcpJsonRpcError::ParseError)
				? TEXT("Parse error") : TEXT("Invalid Request"));
		SendAndClose(ClientSocket, 400, TEXT("application/json"), ErrorBody, {}, HttpReq.Origin);
		return;
	}
	McpRemoteDoor::NoteCall(Rpc.Method, Rpc.Params);

	// A 2026-07-28 request names its version in _meta and has no session: served apart, after the token check.
	if (McpModern::IsModern(Rpc.Params))
	{
		HandleModernRequest(ClientSocket, HttpReq, Rpc, Caller);
		return;
	}

	if (Rpc.bIsNotification && Rpc.Method == TEXT("initialize"))
	{
		SendAndClose(ClientSocket, 400, TEXT("application/json"), FMcpJsonRpc::BuildError(MakeShared<FJsonValueNull>(), FMcpJsonRpc::ErrorInvalidRequest, TEXT("initialize must include an id")), {}, HttpReq.Origin);
		return;
	}

	// Session validation, skipped for initialize and for server/discover, which the 2026-07-28 protocol answers
	// without a session (the capability-token check above still applies to both).
	const bool bSessionless = Rpc.Method == TEXT("initialize") || Rpc.Method == TEXT("server/discover");
	if (!bSessionless)
	{
		FString SessionError;
		ESessionValidationResult SessionStatus = ValidateSession(HttpReq.SessionId, Caller, SessionError);
		if (SessionStatus != ESessionValidationResult::Valid)
		{
			const FString ErrorBody = FMcpJsonRpc::BuildError(
				Rpc.Id, FMcpJsonRpc::ErrorInvalidRequest, SessionError);
			SendAndClose(ClientSocket, GetSessionValidationStatusCode(SessionStatus),
				TEXT("application/json"), ErrorBody, {}, HttpReq.Origin);
			return;
		}
		FString RateLimitError;
		int32 RetryAfter = 0;
		if (!ConsumeSessionRequestBudget(
				HttpReq.SessionId, Rpc.Method == TEXT("tools/call"),
				RateLimitError, &RetryAfter))
		{
			SendAndClose(ClientSocket, 429, TEXT("application/json"),
				FMcpJsonRpc::BuildRateLimitError(Rpc.Id, RateLimitError, RetryAfter),
				FMcpJsonRpc::RetryAfterHeader(RetryAfter), HttpReq.Origin);
			return;
		}
	}

	// MCP-Protocol-Version is required post-initialize; initialize and server/discover are exempt.
	if (!bSessionless && !GuardProtocolVersionHeader(ClientSocket, HttpReq, Rpc.Id, true)) return;

	// Notifications (no id) — 202 Accepted after session validation.
	if (Rpc.bIsNotification)
	{
		UE_LOG(LogMcpNativeTransport, Log,
			TEXT("Received notification: %s"), *Rpc.Method);
		// Cancellation: route notifications/cancelled to the correlation handler.
		if (Rpc.Method == TEXT("notifications/cancelled")) HandleCancelledNotification(Rpc.Params, HttpReq.SessionId);
		SendAndClose(ClientSocket, 202, TEXT("text/plain"), FString(), {}, HttpReq.Origin);
		return;
	}

	// ── Method dispatch ──

	if (Rpc.Method == TEXT("initialize"))
	{
		FString NewSessionId;
		// Extract the remote IP:port for the rate-limit key. ClientSocket
		// may be null in test harnesses; fall back to an empty string so the
		// build key degrades to a clientInfo-only hash (less precise, but
		// never weaker than the prior behavior).
		FString ConnectionRemoteAddr;
		if (ClientSocket)
		{
			TSharedRef<FInternetAddr> RemoteAddr =
				ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
			// FSocket::GetAddress returns void as of UE 5.8 (was bool in earlier
			// versions) and populates RemoteAddr unconditionally. A default-created
			// address is invalid until populated, so IsValid() preserves the
			// original "set remote addr only on success" behavior.
			ClientSocket->GetAddress(*RemoteAddr);
			if (RemoteAddr->IsValid())
			{
				ConnectionRemoteAddr = RemoteAddr->ToString(true);
			}
		}
		// The session opens bound to this request's principal (an app signed in from outside is rate-limited by it alone).
		FString ResponseBody = HandleInitialize(
			Rpc.Params, Rpc.Id, Caller, NewSessionId, ConnectionRemoteAddr);
		if (NewSessionId.IsEmpty())
		{
			SendAndClose(ClientSocket, 429, TEXT("application/json"), ResponseBody, {},
				HttpReq.Origin);
			return;
		}
		TMap<FString, FString> Headers;
		Headers.Add(TEXT("Mcp-Session-Id"), NewSessionId);
		const bool bResponseSent = SendAndClose(
			ClientSocket, 200, TEXT("application/json"), ResponseBody, Headers,
			HttpReq.Origin);
		if (bResponseSent)
		{
			MarkSessionInitializationComplete(NewSessionId);
		}
		else
		{
			{
				FScopeLock Lock(&SessionMutex);
				ForgetSessionLocked(NewSessionId);
			}
			CloseSessionConnections(NewSessionId);
		}
		return;
	}

	if (Rpc.Method == TEXT("server/discover"))
	{
		SendAndClose(ClientSocket, 200, TEXT("application/json"), HandleServerDiscover(Rpc.Id), {}, HttpReq.Origin);
		return;
	}
	// `ping` is an MCP base-protocol utility: an empty result proves liveness.
	// Without this the native surface returned -32601 and a liveness client saw
	// the server as broken.
	if (Rpc.Method == TEXT("ping"))
	{
		SendAndClose(ClientSocket, 200, TEXT("application/json"),
			FMcpJsonRpc::BuildResponse(Rpc.Id, MakeShared<FJsonObject>()), {}, HttpReq.Origin);
		return;
	}

	if (Rpc.Method == TEXT("tools/list"))
	{
		FString ResponseBody = HandleToolsList(Rpc.Id, HttpReq.SessionId);
		SendAndClose(ClientSocket, 200, TEXT("application/json"), ResponseBody, {}, HttpReq.Origin);
		return;
	}

	if (Rpc.Method == TEXT("tools/call"))
	{
		// HandleToolsCall takes ownership of the socket (SSE streaming)
		HandleToolsCall(Rpc.Params, Rpc.Id, ClientSocket, HttpReq.SessionId, HttpReq.Origin);
		return;  // Socket NOT closed here — parked for SSE
	}

	// 2025-11-25 tasks/get, result, list and cancel (Methods/McpNativeTransportTasks.cpp).
	if (HandleTaskRequest(Rpc.Method, Rpc.Params, Rpc.Id, ClientSocket, HttpReq.SessionId, HttpReq.Origin, true)) return;

	// MCP primitive methods (resources/*, prompts/*, completion/complete). Routed
	// after tools/call and strictly before the method-not-found fallback so a
	// backed primitive is never reported as an unknown method.
	if (HandlePrimitiveMethod(Rpc.Method, Rpc.Params, Rpc.Id, ClientSocket, HttpReq.SessionId, HttpReq.Origin))
	{
		return;
	}

	// Unknown method
	FString ErrorBody = FMcpJsonRpc::BuildError(
		Rpc.Id, FMcpJsonRpc::ErrorMethodNotFound,
		FString::Printf(TEXT("Unknown method: %s"), *Rpc.Method));
	SendAndClose(ClientSocket, 200, TEXT("application/json"), ErrorBody, {}, HttpReq.Origin);
}
