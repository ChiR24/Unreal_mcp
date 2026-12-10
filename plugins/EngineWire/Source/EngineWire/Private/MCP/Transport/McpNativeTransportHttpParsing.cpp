#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "MCP/Transport/McpNativeTransportHttpBody.h"

namespace
{
using McpHttpBody::MaxBodySize;

// Headers a proxy or tunnel adds in front of the server: a request that carries one did not come straight from a
// client on this machine, whatever its peer address says.
bool IsForwardingHeader(const FString& Key)
{
	static const TCHAR* const Names[] = { TEXT("Forwarded"), TEXT("X-Forwarded-For"), TEXT("X-Forwarded-Host"),
		TEXT("X-Forwarded-Proto"), TEXT("X-Real-IP"), TEXT("CF-Connecting-IP"), TEXT("True-Client-IP") };
	for (const TCHAR* Name : Names)
	{
		if (Key.Equals(Name, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}
}

bool FMcpNativeTransport::ReadHttpRequest(FSocket* Socket, FParsedHttpRequest& OutRequest)
{
	// Read headers (up to 8KB)
	static constexpr int32 MaxHeaderSize = 8192;
	TArray<uint8> HeaderBuf;
	HeaderBuf.Reserve(MaxHeaderSize);

	const double Deadline = FPlatformTime::Seconds() + 5.0;  // 5s read timeout

	while (HeaderBuf.Num() < MaxHeaderSize)
	{
		if (FPlatformTime::Seconds() > Deadline)
		{
			UE_LOG(LogMcpNativeTransport, Warning, TEXT("HTTP header read timeout"));
			return false;
		}

		uint32 PendingSize = 0;
		uint8 Byte;
		int32 BytesRead = 0;
		if (!Socket->HasPendingData(PendingSize) || !Socket->Recv(&Byte, 1, BytesRead) || BytesRead <= 0)
		{
			FPlatformProcess::Sleep(0.001f);
			continue;
		}

		HeaderBuf.Add(Byte);

		// Check for \r\n\r\n
		const int32 Len = HeaderBuf.Num();
		if (Len >= 4 && HeaderBuf[Len - 4] == '\r' && HeaderBuf[Len - 3] == '\n' && HeaderBuf[Len - 2] == '\r'
			&& HeaderBuf[Len - 1] == '\n')
		{
			break;
		}
	}

	if (HeaderBuf.Num() >= MaxHeaderSize)
	{
		UE_LOG(LogMcpNativeTransport, Warning, TEXT("HTTP headers too large"));
		return false;
	}

	// Parse headers
	FUTF8ToTCHAR HeaderConverter(reinterpret_cast<const ANSICHAR*>(HeaderBuf.GetData()), HeaderBuf.Num());
	FString HeaderStr(HeaderConverter.Length(), HeaderConverter.Get());

	TArray<FString> Lines;
	HeaderStr.ParseIntoArray(Lines, TEXT("\r\n"));
	if (Lines.Num() == 0)
	{
		return false;
	}

	// Request line: "POST /mcp HTTP/1.1"; a query string stays apart from the path it follows.
	TArray<FString> RequestParts;
	Lines[0].ParseIntoArrayWS(RequestParts);
	if (RequestParts.Num() < 2)
	{
		return false;
	}
	OutRequest.Method = RequestParts[0];
	OutRequest.Path = RequestParts[1];
	OutRequest.Path.Split(TEXT("?"), &OutRequest.Path, &OutRequest.Query);

	OutRequest.ContentLength = 0;
	bool bHasContentLength = false;
	bool bHasHost = false;
	bool bChunked = false;
	const TPair<const TCHAR*, FString*> Plain[] = {
		{ TEXT("Mcp-Session-Id"), &OutRequest.SessionId }, { TEXT("Accept"), &OutRequest.Accept },
		{ TEXT("X-MCP-Capability-Token"), &OutRequest.CapabilityToken }, { TEXT("Origin"), &OutRequest.Origin },
		{ TEXT("MCP-Protocol-Version"), &OutRequest.ProtocolVersion }, { TEXT("Mcp-Method"), &OutRequest.McpMethod },
		{ TEXT("Mcp-Name"), &OutRequest.McpName }, { TEXT("Authorization"), &OutRequest.Authorization },
		{ TEXT("Content-Type"), &OutRequest.ContentType } };
	for (int32 i = 1; i < Lines.Num(); ++i)
	{
		FString Key, Value;
		if (!Lines[i].Split(TEXT(":"), &Key, &Value))
		{
			continue;
		}
		Key.TrimStartAndEndInline();
		Value.TrimStartAndEndInline();

		if (Key.Equals(TEXT("Content-Length"), ESearchCase::IgnoreCase))
		{
			int32 ParsedContentLength = 0;
			if (bHasContentLength || !LexTryParseString(ParsedContentLength, *Value))
			{
				UE_LOG(LogMcpNativeTransport, Warning, TEXT("Invalid or repeated Content-Length header: %s"), *Value);
				return false;
			}
			OutRequest.ContentLength = ParsedContentLength;
			bHasContentLength = true;
		}
		else if (Key.Equals(TEXT("Transfer-Encoding"), ESearchCase::IgnoreCase))
		{
			// Only plain chunked framing is read; a coding such as gzip in front of it is refused, not misread.
			if (bChunked || !Value.Equals(TEXT("chunked"), ESearchCase::IgnoreCase))
			{
				UE_LOG(LogMcpNativeTransport, Warning, TEXT("Unsupported Transfer-Encoding: %s"), *Value);
				return false;
			}
			bChunked = true;
		}
		else if (Key.Equals(TEXT("Host"), ESearchCase::IgnoreCase))
		{
			// Two Host headers name two servers: which one the request meant is unknowable (RFC 9112 3.2).
			if (bHasHost)
			{
				UE_LOG(LogMcpNativeTransport, Warning, TEXT("Repeated Host header"));
				return false;
			}
			OutRequest.Host = Value;
			bHasHost = true;
		}
		else if (IsForwardingHeader(Key))
		{
			OutRequest.bForwarded = true;
		}
		else
		{
			for (const TPair<const TCHAR*, FString*>& Field : Plain)
			{
				if (Key.Equals(Field.Key, ESearchCase::IgnoreCase))
				{
					*Field.Value = Value;
				}
			}
		}
	}

	// Both framings at once is how a request is smuggled past a proxy that reads the other one (RFC 9112 6.1).
	if (bChunked && bHasContentLength)
	{
		UE_LOG(LogMcpNativeTransport, Warning, TEXT("Both Content-Length and Transfer-Encoding sent"));
		return false;
	}
	if (OutRequest.ContentLength < 0 || OutRequest.ContentLength > MaxBodySize)
	{
		UE_LOG(LogMcpNativeTransport, Warning,
			TEXT("Invalid HTTP body size: %d bytes"), OutRequest.ContentLength);
		return false;
	}

	TArray<uint8> BodyBuf;
	if (bChunked)
	{
		if (!McpHttpBody::ReadChunked(Socket, BodyBuf, Deadline))
		{
			return false;
		}
		OutRequest.ContentLength = BodyBuf.Num();
	}
	else if (OutRequest.ContentLength > 0)
	{
		BodyBuf.SetNumUninitialized(OutRequest.ContentLength);
		if (!McpHttpBody::ReadExact(Socket, BodyBuf.GetData(), OutRequest.ContentLength, Deadline))
		{
			return false;
		}
	}
	if (BodyBuf.Num() > 0)
	{
		FUTF8ToTCHAR BodyConverter(reinterpret_cast<const ANSICHAR*>(BodyBuf.GetData()), BodyBuf.Num());
		OutRequest.Body = FString(BodyConverter.Length(), BodyConverter.Get());
	}

	return true;
}
