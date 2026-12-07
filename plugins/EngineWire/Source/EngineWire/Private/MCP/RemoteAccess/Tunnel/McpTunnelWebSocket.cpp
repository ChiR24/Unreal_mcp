#include "MCP/RemoteAccess/Tunnel/McpTunnelWebSocket.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "Misc/Base64.h"
#include "Misc/SecureHash.h"

namespace
{
constexpr int32 TunnelMaxMessageBytes = 1024 * 1024;
const ANSICHAR* const WebSocketAcceptGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
}

bool FMcpTunnelWebSocket::Connect(const FString& Authority, const FString& Path, const FString& Protocol, FString& OutError)
{
	FString Host = Authority;
	FString PortText;
	int32 Port = 443;
	if (Authority.Split(TEXT(":"), &Host, &PortText, ESearchCase::CaseSensitive, ESearchDir::FromEnd) && !LexTryParseString(Port, *PortText))
	{
		OutError = TEXT("the tunnel server's port is not a number");
		return false;
	}
	Pending.Reset();
	Message.Reset();
	CloseReason.Reset();
	TArray<uint8> Nonce;
	if (!McpRemoteCrypto::RandomBytes(Nonce, 16) || !Tls.Connect(Host, Port, false, OutError))
	{
		OutError = OutError.IsEmpty() ? TEXT("no random bytes for the WebSocket key") : OutError;
		return false;
	}
	const FString Key = FBase64::Encode(Nonce.GetData(), Nonce.Num());
	const FTCHARToUTF8 Request(*FString::Printf(TEXT("GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n")
		TEXT("Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: %s\r\nUser-Agent: EngineWire\r\n\r\n"),
		*Path, *Authority, *Key, *Protocol));
	if (!Tls.Write(Request.Get(), Request.Length()))
	{
		OutError = TEXT("could not send the WebSocket upgrade");
		return false;
	}
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	int32 HeadEnd = INDEX_NONE;
	uint8 Buffer[4096];
	while (HeadEnd == INDEX_NONE && Pending.Num() < 16384 && FPlatformTime::Seconds() < Deadline)
	{
		const int32 Read = Tls.Read(Buffer, sizeof(Buffer), Deadline - FPlatformTime::Seconds());
		if (Read < 0)
		{
			break;
		}
		Pending.Append(Buffer, Read);
		for (int32 At = 3; At < Pending.Num() && HeadEnd == INDEX_NONE; ++At)
		{
			HeadEnd = FMemory::Memcmp(Pending.GetData() + At - 3, "\r\n\r\n", 4) == 0 ? At + 1 : INDEX_NONE;
		}
	}
	const FUTF8ToTCHAR HeadText(reinterpret_cast<const ANSICHAR*>(Pending.GetData()), FMath::Max(HeadEnd, 0));
	const FString Head(HeadText.Length(), HeadText.Get());
	uint8 Digest[20];
	const FTCHARToUTF8 KeyUtf8(*Key);
	TArray<uint8> Joined(reinterpret_cast<const uint8*>(KeyUtf8.Get()), KeyUtf8.Length());
	Joined.Append(reinterpret_cast<const uint8*>(WebSocketAcceptGuid), FCStringAnsi::Strlen(WebSocketAcceptGuid));
	FSHA1::HashBuffer(Joined.GetData(), Joined.Num(), Digest);
	const FString Accept = FBase64::Encode(Digest, 20);
	TArray<FString> Lines;
	Head.ParseIntoArrayLines(Lines);
	bool bAccepted = false;
	for (const FString& Line : Lines)
	{
		FString Name, Value;
		bAccepted |= Line.Split(TEXT(":"), &Name, &Value) && Name.TrimStartAndEnd().Equals(TEXT("Sec-WebSocket-Accept"), ESearchCase::IgnoreCase)
			&& Value.TrimStartAndEnd().Equals(Accept, ESearchCase::CaseSensitive);
	}
	if (!Head.StartsWith(TEXT("HTTP/1.1 101")) || !bAccepted)
	{
		OutError = FString::Printf(TEXT("the bridge refused the WebSocket upgrade: %s"), *Head.Left(Head.Find(TEXT("\r\n"))));
		Tls.Close();
		return false;
	}
	Pending.RemoveAt(0, HeadEnd);
	return true;
}

bool FMcpTunnelWebSocket::SendFrame(uint8 Opcode, const uint8* Data, int32 Size)
{
	// Client frames are masked (RFC 6455 5.3); the mask only defeats proxy cache poisoning, so it needs no CSPRNG.
	TArray<uint8> Frame;
	Frame.Reserve(Size + 14);
	Frame.Add(0x80 | Opcode);
	if (Size < 126)
	{
		Frame.Add(0x80 | static_cast<uint8>(Size));
	}
	else if (Size <= 0xFFFF)
	{
		Frame.Append({ static_cast<uint8>(0x80 | 126), static_cast<uint8>(Size >> 8), static_cast<uint8>(Size & 0xFF) });
	}
	else
	{
		Frame.Add(0x80 | 127);
		for (int32 Shift = 56; Shift >= 0; Shift -= 8)
		{
			Frame.Add(static_cast<uint8>((static_cast<uint64>(Size) >> Shift) & 0xFF));
		}
	}
	const uint32 MaskWord = FMath::Rand() ^ (static_cast<uint32>(FPlatformTime::Cycles()) << 7);
	const uint8 Mask[4] = { static_cast<uint8>(MaskWord), static_cast<uint8>(MaskWord >> 8), static_cast<uint8>(MaskWord >> 16),
		static_cast<uint8>(MaskWord >> 24) };
	Frame.Append(Mask, 4);
	const int32 Start = Frame.Num();
	Frame.Append(Data, Size);
	for (int32 Index = 0; Index < Size; ++Index)
	{
		Frame[Start + Index] ^= Mask[Index & 3];
	}
	return Tls.Write(Frame.GetData(), Frame.Num());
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

int32 FMcpTunnelWebSocket::TakeFrame(uint8& OutOpcode, bool& bOutFinal, TArray<uint8>& OutPayload)
{
	if (Pending.Num() < 2)
	{
		return 0;
	}
	bOutFinal = (Pending[0] & 0x80) != 0;
	OutOpcode = Pending[0] & 0x0F;
	const bool bMasked = (Pending[1] & 0x80) != 0;
	uint64 Length = Pending[1] & 0x7F;
	int32 At = 2;
	const int32 Extra = Length == 126 ? 2 : Length == 127 ? 8 : 0;
	if (Pending.Num() < At + Extra + (bMasked ? 4 : 0))
	{
		return 0;
	}
	if (Extra > 0)
	{
		Length = 0;
		for (int32 Index = 0; Index < Extra; ++Index)
		{
			Length = (Length << 8) | Pending[At++];
		}
	}
	if (Length > static_cast<uint64>(TunnelMaxMessageBytes))
	{
		return -1;
	}
	const uint8* Mask = bMasked ? Pending.GetData() + At : nullptr;
	At += bMasked ? 4 : 0;
	if (Pending.Num() < At + static_cast<int32>(Length))
	{
		return 0;
	}
	OutPayload = TArray<uint8>(Pending.GetData() + At, static_cast<int32>(Length));
	for (int32 Index = 0; Mask && Index < OutPayload.Num(); ++Index)
	{
		OutPayload[Index] ^= Mask[Index & 3];
	}
	Pending.RemoveAt(0, At + static_cast<int32>(Length));
	return 1;
}

bool FMcpTunnelWebSocket::Pump(double WaitSeconds, TFunctionRef<void(const FString&)> OnText,
	TFunctionRef<void(TArrayView<const uint8>)> OnBinary)
{
	uint8 Buffer[16384];
	const int32 Read = Tls.IsOpen() ? Tls.Read(Buffer, sizeof(Buffer), WaitSeconds) : -1;
	if (Read < 0)
	{
		CloseReason = CloseReason.IsEmpty() ? TEXT("the bridge connection closed") : CloseReason;
		Tls.Close();
		return false;
	}
	Pending.Append(Buffer, Read);
	uint8 Opcode = 0;
	bool bFinal = false;
	TArray<uint8> Payload;
	for (int32 Taken = TakeFrame(Opcode, bFinal, Payload); Taken != 0; Taken = TakeFrame(Opcode, bFinal, Payload))
	{
		if (Taken < 0 || (Opcode == 0 && Message.Num() + Payload.Num() > TunnelMaxMessageBytes))
		{
			CloseReason = TEXT("the bridge sent a malformed or oversized frame");
			Close(1009);
			return false;
		}
		if (Opcode == 8)
		{
			const int32 Code = Payload.Num() >= 2 ? (Payload[0] << 8) | Payload[1] : 1005;
			CloseReason = FString::Printf(TEXT("the bridge closed (%d)"), Code);
			Close(1000);
			return false;
		}
		if (Opcode == 9)
		{
			SendFrame(10, Payload.GetData(), Payload.Num());
			continue;
		}
		if (Opcode == 10)
		{
			continue;
		}
		MessageOpcode = Opcode == 0 ? MessageOpcode : Opcode;
		Message.Append(Payload);
		if (!bFinal)
		{
			continue;
		}
		if (MessageOpcode == 1)
		{
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Message.GetData()), Message.Num());
			OnText(FString(Text.Length(), Text.Get()));
		}
		else if (MessageOpcode == 2)
		{
			OnBinary(TArrayView<const uint8>(Message.GetData(), Message.Num()));
		}
		Message.Reset();
	}
	return true;
}

void FMcpTunnelWebSocket::Close(uint16 Code)
{
	if (Tls.IsOpen())
	{
		const uint8 Payload[2] = { static_cast<uint8>(Code >> 8), static_cast<uint8>(Code & 0xFF) };
		SendFrame(8, Payload, 2);
	}
	Tls.Close();
}
