#pragma once

#include "CoreMinimal.h"

/**
 * The bridge's wire format with no socket in it: the WebSocket upgrade answer and frames (RFC 6455).
 */
namespace McpTunnelWire
{
	/** The most bytes one message may hold, all of its fragments together. */
	constexpr int32 MaxMessageBytes = 1024 * 1024;

	/** Whether Head (the status line and headers) accepts the upgrade asked for with Key and Protocol (RFC 6455 4.1):
	 *  status 101, Upgrade: websocket, a Connection header with the Upgrade token, one Sec-WebSocket-Accept made from
	 *  Key, no extension (none is offered), and no subprotocol other than Protocol. */
	bool AcceptsUpgrade(const FString& Head, const FString& Key, const FString& Protocol);

	/** A whole client frame (FIN set) of Opcode carrying Data, masked with the 4 bytes at Mask (RFC 6455 5.2, 5.3). */
	void EncodeFrame(uint8 Opcode, const uint8* Data, int32 Size, const uint8* Mask, TArray<uint8>& Out);
}

/**
 * Reads the frames a server sends (RFC 6455 5) and joins fragments into whole messages of at most MaxMessageBytes. A
 * masked frame, a reserved bit or opcode, a fragmented or long control frame, a continuation with no message open, and
 * a new message while one is open are malformed; after a failure it reads nothing more.
 */
class FMcpTunnelFrameReader
{
public:
	enum class EEvent : uint8 { NeedMore, Text, Binary, Ping, Pong, Close, Malformed, TooBig };

	void Append(const uint8* Data, int32 Size) { Pending.Append(Data, Size); }
	/** The next whole message or control frame, its bytes in OutPayload; NeedMore until more bytes come. */
	EEvent Next(TArray<uint8>& OutPayload);
	void Reset();

private:
	EEvent Fail(EEvent Event);

	TArray<uint8> Pending;
	TArray<uint8> Message;
	uint8 MessageOpcode = 0;   // 1 or 2 while a fragmented message is open, else 0
	EEvent Failed = EEvent::NeedMore;
};
