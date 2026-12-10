#include "MCP/RemoteAccess/Tunnel/McpTunnelWire.h"

#include "Dom/JsonObject.h"
#include "Misc/Base64.h"
#include "Misc/SecureHash.h"

namespace
{
const ANSICHAR* const WebSocketAcceptGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

// A whole JSON number (a string or a bool that reads as one is not).
bool TunnelWholeNumber(const FJsonObject& Message, const TCHAR* Field, double& OutNumber)
{
	const TSharedPtr<FJsonValue> Value = Message.TryGetField(Field);
	return Value.IsValid() && Value->Type == EJson::Number && Value->TryGetNumber(OutNumber) && FMath::IsFinite(OutNumber)
		&& FMath::FloorToDouble(OutNumber) == OutNumber;
}
}

namespace McpTunnelWire
{
bool AcceptsUpgrade(const FString& Head, const FString& Key, const FString& Protocol)
{
	TArray<FString> Lines;
	Head.ParseIntoArrayLines(Lines);
	TArray<FString> Status;
	if (Lines.Num() > 0)
	{
		Lines[0].ParseIntoArrayWS(Status);
	}
	if (Status.Num() < 2 || !Status[0].Equals(TEXT("HTTP/1.1"), ESearchCase::CaseSensitive) || Status[1] != TEXT("101"))
	{
		return false;
	}
	TMap<FString, TArray<FString>> Headers;
	for (int32 Index = 1; Index < Lines.Num(); ++Index)
	{
		FString Name, Value;
		if (!Lines[Index].Split(TEXT(":"), &Name, &Value) || Name.TrimStartAndEnd().IsEmpty())
		{
			return false;
		}
		Headers.FindOrAdd(Name.TrimStartAndEnd().ToLower()).Add(Value.TrimStartAndEnd());
	}
	const TArray<FString> None;
	auto Values = [&Headers, &None](const TCHAR* Name) -> const TArray<FString>&
	{
		const TArray<FString>* Found = Headers.Find(Name);
		return Found ? *Found : None;
	};
	bool bConnectionUpgrade = false;
	for (const FString& Value : Values(TEXT("connection")))
	{
		TArray<FString> Tokens;
		Value.ParseIntoArray(Tokens, TEXT(","));
		for (const FString& Token : Tokens)
		{
			bConnectionUpgrade |= Token.TrimStartAndEnd().Equals(TEXT("Upgrade"), ESearchCase::IgnoreCase);
		}
	}
	for (const FString& Extension : Values(TEXT("sec-websocket-extensions")))
	{
		if (!Extension.IsEmpty())
		{
			return false;
		}
	}
	uint8 Digest[20];
	const FTCHARToUTF8 KeyUtf8(*Key);
	TArray<uint8> Joined(reinterpret_cast<const uint8*>(KeyUtf8.Get()), KeyUtf8.Length());
	Joined.Append(reinterpret_cast<const uint8*>(WebSocketAcceptGuid), FCStringAnsi::Strlen(WebSocketAcceptGuid));
	FSHA1::HashBuffer(Joined.GetData(), Joined.Num(), Digest);
	const TArray<FString>& Upgrade = Values(TEXT("upgrade"));
	const TArray<FString>& Accept = Values(TEXT("sec-websocket-accept"));
	const TArray<FString>& Chosen = Values(TEXT("sec-websocket-protocol"));
	return Upgrade.Num() == 1 && Upgrade[0].Equals(TEXT("websocket"), ESearchCase::IgnoreCase) && bConnectionUpgrade
		&& Accept.Num() == 1 && Accept[0].Equals(FBase64::Encode(Digest, 20), ESearchCase::CaseSensitive)
		&& (Chosen.Num() == 0 || (Chosen.Num() == 1 && Chosen[0].Equals(Protocol, ESearchCase::CaseSensitive)));
}

void EncodeFrame(uint8 Opcode, const uint8* Data, int32 Size, const uint8* Mask, TArray<uint8>& Out)
{
	Out.Reset(Size + 14);
	Out.Add(0x80 | Opcode);
	if (Size < 126)
	{
		Out.Add(0x80 | static_cast<uint8>(Size));
	}
	else if (Size <= 0xFFFF)
	{
		Out.Append({ static_cast<uint8>(0x80 | 126), static_cast<uint8>(Size >> 8), static_cast<uint8>(Size & 0xFF) });
	}
	else
	{
		Out.Add(0x80 | 127);
		for (int32 Shift = 56; Shift >= 0; Shift -= 8)
		{
			Out.Add(static_cast<uint8>((static_cast<uint64>(Size) >> Shift) & 0xFF));
		}
	}
	Out.Append(Mask, 4);
	const int32 Start = Out.Num();
	Out.Append(Data, Size);
	for (int32 Index = 0; Index < Size; ++Index)
	{
		Out[Start + Index] ^= Mask[Index & 3];
	}
}

bool ConnId(const FJsonObject& Message, uint32& OutConn)
{
	double Number = 0.0;
	if (!TunnelWholeNumber(Message, TEXT("conn"), Number) || Number < 0.0 || Number > 4294967295.0)
	{
		return false;
	}
	OutConn = static_cast<uint32>(Number);
	return true;
}

bool WholeNumber(const FJsonObject& Message, const TCHAR* Field, int64& OutValue)
{
	// -2^63 and 2^63 are exact doubles; 2^63 itself does not fit.
	double Number = 0.0;
	if (!TunnelWholeNumber(Message, Field, Number) || Number < -9223372036854775808.0 || Number >= 9223372036854775808.0)
	{
		return false;
	}
	OutValue = static_cast<int64>(Number);
	return true;
}
}

FMcpTunnelFrameReader::EEvent FMcpTunnelFrameReader::Next(TArray<uint8>& OutPayload)
{
	while (Failed == EEvent::NeedMore && Pending.Num() >= 2)
	{
		const bool bFinal = (Pending[0] & 0x80) != 0;
		const uint8 Opcode = Pending[0] & 0x0F;
		const bool bControl = (Opcode & 0x08) != 0;
		uint64 Length = Pending[1] & 0x7F;
		// No extension is negotiated (so no reserved bit), a server never masks (5.1), opcodes 3-7 and 11-15 are
		// reserved, and a control frame is whole and short (5.5).
		if ((Pending[0] & 0x70) != 0 || (Pending[1] & 0x80) != 0 || (Opcode > 2 && Opcode < 8) || Opcode > 10
			|| (bControl && (!bFinal || Length > 125)))
		{
			return Fail(EEvent::Malformed);
		}
		const int32 Extra = Length == 126 ? 2 : Length == 127 ? 8 : 0;
		if (Pending.Num() < 2 + Extra)
		{
			return EEvent::NeedMore;
		}
		Length = Extra > 0 ? 0 : Length;
		for (int32 Index = 0; Index < Extra; ++Index)
		{
			Length = (Length << 8) | Pending[2 + Index];
		}
		if (Length > static_cast<uint64>(McpTunnelWire::MaxMessageBytes))
		{
			return Fail(EEvent::TooBig);
		}
		const int32 Start = 2 + Extra;
		const int32 Size = static_cast<int32>(Length);
		if (Pending.Num() < Start + Size)
		{
			return EEvent::NeedMore;
		}
		const TArrayView<const uint8> Payload(Pending.GetData() + Start, Size);
		if (bControl)
		{
			OutPayload = TArray<uint8>(Payload.GetData(), Payload.Num());
			Pending.RemoveAt(0, Start + Size);
			return Opcode == 8 ? EEvent::Close : Opcode == 9 ? EEvent::Ping : EEvent::Pong;
		}
		// A continuation needs an open message, and a new message may not start inside one (5.4).
		if ((Opcode == 0) != (MessageOpcode != 0))
		{
			return Fail(EEvent::Malformed);
		}
		if (Message.Num() + Size > McpTunnelWire::MaxMessageBytes)
		{
			return Fail(EEvent::TooBig);
		}
		MessageOpcode = Opcode == 0 ? MessageOpcode : Opcode;
		Message.Append(Payload.GetData(), Payload.Num());
		Pending.RemoveAt(0, Start + Size);
		if (bFinal)
		{
			const uint8 Done = MessageOpcode;
			MessageOpcode = 0;
			OutPayload = MoveTemp(Message);
			Message.Reset();
			return Done == 1 ? EEvent::Text : EEvent::Binary;
		}
	}
	return Failed;
}

void FMcpTunnelFrameReader::Reset()
{
	Pending.Reset();
	Message.Reset();
	MessageOpcode = 0;
	Failed = EEvent::NeedMore;
}

FMcpTunnelFrameReader::EEvent FMcpTunnelFrameReader::Fail(EEvent Event)
{
	Failed = Event;
	Pending.Reset();
	Message.Reset();
	return Event;
}
