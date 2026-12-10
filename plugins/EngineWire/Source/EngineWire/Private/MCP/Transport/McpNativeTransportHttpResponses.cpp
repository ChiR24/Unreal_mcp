#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"

bool FMcpNativeTransport::SendHttpResponse(FSocket* Socket, int32 StatusCode,
	const FString& ContentType, const FString& Body,
	const TMap<FString, FString>& ExtraHeaders,
	const FString& CorsOrigin)
{
	static const TMap<int32, const TCHAR*> StatusTexts = { { 200, TEXT("OK") }, { 201, TEXT("Created") },
		{ 202, TEXT("Accepted") }, { 204, TEXT("No Content") }, { 302, TEXT("Found") }, { 303, TEXT("See Other") },
		{ 400, TEXT("Bad Request") }, { 401, TEXT("Unauthorized") }, { 403, TEXT("Forbidden") }, { 404, TEXT("Not Found") },
		{ 405, TEXT("Method Not Allowed") }, { 406, TEXT("Not Acceptable") }, { 421, TEXT("Misdirected Request") },
		{ 429, TEXT("Too Many Requests") }, { 500, TEXT("Internal Server Error") }, { 503, TEXT("Service Unavailable") } };
	McpRemoteDoor::NoteStatus(StatusCode);
	const TCHAR* const* Known = StatusTexts.Find(StatusCode);
	const FString StatusText = Known ? *Known : TEXT("Unknown");

	// Every JSON answer to a 2026-07-28 request carries the result fields that revision requires.
	const McpModern::FCall& Modern = McpModern::Current();
	const bool bJson = ContentType == TEXT("application/json");
	const FString Sent = Modern.bActive && bJson ? McpModern::StampResponseBody(Body, Modern.Method)
		: Modern.bCreateTask && bJson ? AnswerAsTask(Body) : Body;
	FTCHARToUTF8 BodyUtf8(*Sent);
	const int32 BodyLength = BodyUtf8.Length();

	FString Response = FString::Printf(
		TEXT("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n"),
		StatusCode, *StatusText, *ContentType, BodyLength);
	AppendCorsHeaders(Response, CorsOrigin);

	for (const auto& [Key, Value] : ExtraHeaders)
	{
		Response += FString::Printf(TEXT("%s: %s\r\n"), *Key, *Value);
	}
	Response += TEXT("\r\n");

	// Send header + body
	FTCHARToUTF8 HeaderUtf8(*Response);
	if (!SendAllBytes(Socket, reinterpret_cast<const uint8*>(HeaderUtf8.Get()),
		HeaderUtf8.Length()))
	{
		return false;
	}

	if (BodyLength > 0)
	{
		if (!SendAllBytes(Socket, reinterpret_cast<const uint8*>(BodyUtf8.Get()),
			BodyLength))
		{
			return false;
		}
	}

	return true;
}

bool FMcpNativeTransport::SendAndClose(FSocket* ClientSocket, int32 StatusCode,
	const FString& ContentType, const FString& Body,
	const TMap<FString, FString>& ExtraHeaders, const FString& CorsOrigin)
{
	const bool bSent = SendHttpResponse(ClientSocket, StatusCode, ContentType, Body, ExtraHeaders, CorsOrigin);
	ClientSocket->Close();
	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSub) SocketSub->DestroySocket(ClientSocket);
	return bSent;
}

bool FMcpNativeTransport::SendSSEHeaders(FSocket* Socket, const FString& SessionId,
	const FString& CorsOrigin)
{
	McpRemoteDoor::NoteStatus(200);
	FString Headers = TEXT("HTTP/1.1 200 OK\r\n")
		TEXT("Content-Type: text/event-stream\r\n")
		TEXT("Cache-Control: no-cache\r\n")
		TEXT("Connection: keep-alive\r\n");
	// A 2026-07-28 call has no session to name.
	if (!SessionId.IsEmpty())
	{
		Headers += FString::Printf(TEXT("Mcp-Session-Id: %s\r\n"), *SessionId);
	}
	AppendCorsHeaders(Headers, CorsOrigin);
	Headers += TEXT("\r\n");

	FTCHARToUTF8 Utf8(*Headers);
	return SendAllBytes(Socket, reinterpret_cast<const uint8*>(Utf8.Get()),
		Utf8.Length());
}

bool FMcpNativeTransport::IsCorsEnabled() const
{
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	// Route through the store (READ-ONLY: never auto-generates) so CORS is only
	// enabled when an effective token is already available (explicit setting or
	// persisted file), matching the auth path. An unauthenticated preflight must
	// never create the token file as a side effect.
	const FString EffectiveToken =
		McpCapabilityTokenStore::ResolveEffectiveToken(Settings, /*bAutoGenerate=*/false);
	return (ListenHost == TEXT("127.0.0.1") || ListenHost == TEXT("::1"))
		&& Settings
		&& Settings->bRequireCapabilityToken
		&& !EffectiveToken.IsEmpty();
}

bool FMcpNativeTransport::IsAllowedCorsOrigin(const FString& Origin) const
{
	// Through the remote door every request carries its own Bearer token (no cookie rides along), so any https page may
	// call it; the local door keeps its localhost-only rule.
	if (McpRemoteDoor::IsRemoteRequest())
	{
		return McpRemoteAccess::IsAllowedRemoteOrigin(Origin);
	}
	if (!IsCorsEnabled())
	{
		return false;
	}

	const FString TrimmedOrigin = Origin.TrimStartAndEnd();
	if (TrimmedOrigin.IsEmpty() || TrimmedOrigin.Equals(TEXT("null"), ESearchCase::IgnoreCase) ||
		TrimmedOrigin.Contains(TEXT("\r")) || TrimmedOrigin.Contains(TEXT("\n")))
	{
		return false;
	}

	FString Scheme;
	FString Remainder;
	if (!TrimmedOrigin.Split(TEXT("://"), &Scheme, &Remainder))
	{
		return false;
	}
	if (!Scheme.Equals(TEXT("http"), ESearchCase::IgnoreCase) &&
		!Scheme.Equals(TEXT("https"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	if (Remainder.IsEmpty() || Remainder.Contains(TEXT("/")))
	{
		return false;
	}

	auto IsDigitsOnly = [](const FString& Value) -> bool
	{
		if (Value.IsEmpty())
		{
			return false;
		}
		for (const TCHAR Character : Value)
		{
			if (Character < '0' || Character > '9')
			{
				return false;
			}
		}
		return true;
	};
	auto IsValidPort = [&IsDigitsOnly](const FString& PortText) -> bool
	{
		if (!IsDigitsOnly(PortText))
		{
			return false;
		}

		int32 PortNumber = 0;
		if (!LexTryParseString(PortNumber, *PortText))
		{
			return false;
		}
		return PortNumber > 0 && PortNumber <= 65535;
	};

	FString Host = Remainder;
	if (Host.StartsWith(TEXT("[")))
	{
		int32 EndBracket = INDEX_NONE;
		if (!Host.FindChar(TEXT(']'), EndBracket) || EndBracket <= 1)
		{
			return false;
		}

		const FString PortSuffix = Host.Mid(EndBracket + 1);
		if (!PortSuffix.IsEmpty())
		{
			if (!PortSuffix.StartsWith(TEXT(":")) || !IsValidPort(PortSuffix.Mid(1)))
			{
				return false;
			}
		}

		const FString BracketedHost = Host.Mid(1, EndBracket - 1);
		if (BracketedHost != TEXT("::1"))
		{
			return false;
		}
		Host = BracketedHost;
	}
	else
	{
		FString HostOnly;
		FString Port;
		if (Host.Split(TEXT(":"), &HostOnly, &Port))
		{
			if (!IsValidPort(Port))
			{
				return false;
			}
			Host = HostOnly;
		}
	}

	return Host.Equals(TEXT("localhost"), ESearchCase::IgnoreCase) ||
		Host == TEXT("127.0.0.1") ||
		Host == TEXT("::1");
}

void FMcpNativeTransport::AppendCorsHeaders(FString& Response, const FString& Origin) const
{
	if (!IsAllowedCorsOrigin(Origin))
	{
		return;
	}

	Response += FString::Printf(TEXT("Access-Control-Allow-Origin: %s\r\n"), *Origin.TrimStartAndEnd());
	Response += TEXT("Vary: Origin\r\n");
	Response += TEXT("Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n");
	Response += TEXT("Access-Control-Allow-Headers: Content-Type, Accept, Mcp-Session-Id, MCP-Protocol-Version, Mcp-Method, Mcp-Name, X-MCP-Capability-Token, Authorization\r\n");
	Response += TEXT("Access-Control-Expose-Headers: Mcp-Session-Id, MCP-Protocol-Version, WWW-Authenticate\r\n");
}

bool FMcpNativeTransport::WriteSSEEvent(FSSEConnection& Conn, const FString& EventData)
{
	FScopeLock Lock(&Conn.WriteMutex);
	return Conn.Socket && SendSSEFrame(Conn.Socket, EventData);
}
