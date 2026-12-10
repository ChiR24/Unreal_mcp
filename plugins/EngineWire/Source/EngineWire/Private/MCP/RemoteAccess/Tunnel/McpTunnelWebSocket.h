#pragma once

#include "CoreMinimal.h"
#include "MCP/RemoteAccess/Net/McpRemoteTlsClient.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelWire.h"

/**
 * A WebSocket client (RFC 6455) over FMcpTlsClient, for the tunnel's bridge. Its own thread drives it with Pump, so
 * nothing waits for the game thread (the engine's WebSockets module delivers its events there, and a long editor
 * operation would stall the tunnel's heartbeats).
 */
class FMcpTunnelWebSocket
{
public:
	/** Opens wss://Authority/Path (host, or host:port) offering Protocol; false with OutError, and TLS closed, when the
	 *  upgrade is not accepted. */
	bool Connect(const FString& Authority, const FString& Path, const FString& Protocol, FString& OutError);

	/** False when the frame could not be sent whole; the socket is then closed (a cut frame leaves the stream unreadable),
	 *  with the reason in CloseReason. */
	bool SendText(const FString& Text);
	bool SendBinary(const uint8* Data, int32 Size);

	/** Reads for up to WaitSeconds and hands each whole message on; a ping is answered here, within the usual send limit.
	 *  False once the socket closed, with the reason in CloseReason. */
	bool Pump(double WaitSeconds, TFunctionRef<void(const FString&)> OnText, TFunctionRef<void(TArrayView<const uint8>)> OnBinary);

	void Close(uint16 Code = 1000);
	/** True from an accepted upgrade until the socket closes. */
	bool IsOpen() const { return bOpen && Tls.IsOpen(); }

	FString CloseReason;

private:
	bool SendFrame(uint8 Opcode, const uint8* Data, int32 Size);
	/** Closes TLS without a close frame and keeps the first reason; always false. */
	bool Fail(const TCHAR* Reason);

	FMcpTlsClient Tls;
	FMcpTunnelFrameReader Reader;
	bool bOpen = false;
};
