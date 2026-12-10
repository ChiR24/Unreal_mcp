#include "MCP/RemoteAccess/Tunnel/McpTunnelWebSocket.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "Misc/Base64.h"

bool FMcpTunnelWebSocket::Connect(const FString& Authority, const FString& Path, const FString& Protocol, FString& OutError)
{
	bOpen = false;
	Tls.Close();
	Reader.Reset();
	CloseReason.Reset();
	FString Host = Authority;
	FString PortText;
	int32 Port = 443;
	if (Authority.Split(TEXT(":"), &Host, &PortText, ESearchCase::CaseSensitive, ESearchDir::FromEnd) && !LexTryParseString(Port, *PortText))
	{
		OutError = TEXT("the tunnel server's port is not a number");
		return false;
	}
	TArray<uint8> Nonce;
	if (!McpRemoteCrypto::RandomBytes(Nonce, 16))
	{
		OutError = TEXT("no random bytes for the WebSocket key");
		return false;
	}
	if (!Tls.Connect(Host, Port, false, OutError))
	{
		return false;
	}
	const FString Key = FBase64::Encode(Nonce.GetData(), Nonce.Num());
	const FTCHARToUTF8 Request(*FString::Printf(TEXT("GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n")
		TEXT("Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: %s\r\nUser-Agent: EngineWire\r\n\r\n"),
		*Path, *Authority, *Key, *Protocol));
	if (!Tls.Write(Request.Get(), Request.Length()))
	{
		OutError = TEXT("could not send the WebSocket upgrade");
		Tls.Close();
		return false;
	}
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	TArray<uint8> Received;
	int32 HeadEnd = INDEX_NONE;
	uint8 Buffer[4096];
	while (HeadEnd == INDEX_NONE && Received.Num() < 16384 && FPlatformTime::Seconds() < Deadline)
	{
		const int32 Read = Tls.Read(Buffer, sizeof(Buffer), Deadline - FPlatformTime::Seconds());
		if (Read < 0)
		{
			break;
		}
		Received.Append(Buffer, Read);
		for (int32 At = 3; At < Received.Num() && HeadEnd == INDEX_NONE; ++At)
		{
			HeadEnd = FMemory::Memcmp(Received.GetData() + At - 3, "\r\n\r\n", 4) == 0 ? At + 1 : INDEX_NONE;
		}
	}
	const FUTF8ToTCHAR HeadText(reinterpret_cast<const ANSICHAR*>(Received.GetData()), FMath::Max(HeadEnd, 0));
	const FString Head(HeadText.Length(), HeadText.Get());
	// The attach token goes out only once the server has confirmed the upgrade in full.
	if (HeadEnd == INDEX_NONE || !McpTunnelWire::AcceptsUpgrade(Head, Key, Protocol))
	{
		const int32 LineEnd = Head.Find(TEXT("\r\n"));
		OutError = FString::Printf(TEXT("the bridge refused the WebSocket upgrade: %s"),
			HeadEnd == INDEX_NONE ? TEXT("no complete answer") : *Head.Left(FMath::Min(LineEnd, 100)));
		Tls.Close();
		return false;
	}
	Reader.Append(Received.GetData() + HeadEnd, Received.Num() - HeadEnd);
	bOpen = true;
	return true;
}

bool FMcpTunnelWebSocket::Fail(const TCHAR* Reason)
{
	CloseReason = CloseReason.IsEmpty() ? FString(Reason) : CloseReason;
	bOpen = false;
	Tls.Close();
	return false;
}

bool FMcpTunnelWebSocket::SendFrame(uint8 Opcode, const uint8* Data, int32 Size)
{
	if (!IsOpen())
	{
		return false;
	}
	// Client frames are masked with a fresh key from the CSPRNG (RFC 6455 5.3); none is sent without one.
	TArray<uint8> Mask;
	if (!McpRemoteCrypto::RandomBytes(Mask, 4))
	{
		return Fail(TEXT("no random bytes for a frame mask"));
	}
	TArray<uint8> Frame;
	McpTunnelWire::EncodeFrame(Opcode, Data, Size, Mask.GetData(), Frame);
	return Tls.Write(Frame.GetData(), Frame.Num()) || Fail(TEXT("could not send to the bridge"));
}

bool FMcpTunnelWebSocket::SendText(const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text);
	return SendFrame(1, reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

bool FMcpTunnelWebSocket::SendBinary(const uint8* Data, int32 Size)
{
	return SendFrame(2, Data, Size);
}

bool FMcpTunnelWebSocket::Pump(double WaitSeconds, TFunctionRef<void(const FString&)> OnText,
	TFunctionRef<void(TArrayView<const uint8>)> OnBinary)
{
	uint8 Buffer[16384];
	const int32 Read = IsOpen() ? Tls.Read(Buffer, sizeof(Buffer), WaitSeconds) : -1;
	if (Read < 0)
	{
		return Fail(TEXT("the bridge connection closed"));
	}
	Reader.Append(Buffer, Read);
	using EEvent = FMcpTunnelFrameReader::EEvent;
	TArray<uint8> Payload;
	for (EEvent Event = Reader.Next(Payload); Event != EEvent::NeedMore && IsOpen(); Event = Reader.Next(Payload))
	{
		if (Event == EEvent::Text)
		{
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Payload.GetData()), Payload.Num());
			OnText(FString(Text.Length(), Text.Get()));
		}
		else if (Event == EEvent::Binary)
		{
			OnBinary(TArrayView<const uint8>(Payload.GetData(), Payload.Num()));
		}
		else if (Event == EEvent::Ping && !SendFrame(10, Payload.GetData(), Payload.Num()))
		{
			return false;
		}
		else if (Event == EEvent::Close)
		{
			const int32 Code = Payload.Num() >= 2 ? (Payload[0] << 8) | Payload[1] : 1005;
			CloseReason = FString::Printf(TEXT("the bridge closed (%d)"), Code);
			Close(1000);
			return false;
		}
		else if (Event == EEvent::Malformed || Event == EEvent::TooBig)
		{
			CloseReason = Event == EEvent::TooBig ? TEXT("the bridge sent a message over 1 MiB") : TEXT("the bridge sent a malformed frame");
			Close(Event == EEvent::TooBig ? 1009 : 1002);
			return false;
		}
	}
	return IsOpen() || Fail(TEXT("the bridge connection closed"));
}

void FMcpTunnelWebSocket::Close(uint16 Code)
{
	if (IsOpen())
	{
		const uint8 Payload[2] = { static_cast<uint8>(Code >> 8), static_cast<uint8>(Code & 0xFF) };
		SendFrame(8, Payload, 2);
	}
	bOpen = false;
	Tls.Close();
}
