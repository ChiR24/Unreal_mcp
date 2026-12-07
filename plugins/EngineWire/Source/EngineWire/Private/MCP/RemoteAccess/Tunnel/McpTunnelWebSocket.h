#pragma once

#include "CoreMinimal.h"
#include "MCP/RemoteAccess/Net/McpRemoteTlsClient.h"

/**
 * A WebSocket client (RFC 6455) over FMcpTlsClient, for the tunnel's bridge. Its own thread drives it with Pump, so
 * nothing waits for the game thread (the engine's WebSockets module delivers its events there, and a long editor
 * operation would stall the tunnel's heartbeats).
 */
class FMcpTunnelWebSocket
{
public:
	/** Opens wss://Authority/Path (host, or host:port) offering Protocol; false with OutError when the upgrade is not
	 *  accepted. */
	bool Connect(const FString& Authority, const FString& Path, const FString& Protocol, FString& OutError);

	bool SendText(const FString& Text);
	bool SendBinary(const uint8* Data, int32 Size);

	/** Reads for up to WaitSeconds and hands each whole message on (pings answered here); false once the socket closed,
	 *  with the reason in CloseReason. */
	bool Pump(double WaitSeconds, TFunctionRef<void(const FString&)> OnText, TFunctionRef<void(TArrayView<const uint8>)> OnBinary);

	void Close(uint16 Code = 1000);
	bool IsOpen() const { return Tls.IsOpen(); }

	FString CloseReason;

private:
	bool SendFrame(uint8 Opcode, const uint8* Data, int32 Size);
	/** Takes one whole frame off the front of Pending: 1 taken, 0 needs more bytes, -1 malformed. */
	int32 TakeFrame(uint8& OutOpcode, bool& bOutFinal, TArray<uint8>& OutPayload);

	FMcpTlsClient Tls;
	TArray<uint8> Pending;
	TArray<uint8> Message;
	uint8 MessageOpcode = 0;
};
