#pragma once

#include "CoreMinimal.h"

class FSocket;
struct ssl_st;
struct ssl_ctx_st;
struct bio_st;

/**
 * One public connection through the tunnel: the visitor's TLS ends here, with the tunnel's certificate and a key that
 * never leaves this machine (the tunnel server sees only ciphertext), and the plain HTTP inside goes to the remote door
 * on 127.0.0.1. OpenSSL works through memory BIOs; the bridge's thread drives every channel with Step.
 */
class FMcpTunnelChannel
{
public:
	/** Connections one bridge serves at a time (advertised as max_conns); the remote door takes 16 of them at once. */
	static constexpr int32 MaxChannels = 64;
	/** The most bytes one data frame carries (docs/protocol.md "Frames"). */
	static constexpr int32 MaxPayload = 32 * 1024;

	FMcpTunnelChannel(uint32 InConn, int32 InDoorPort);
	~FMcpTunnelChannel();
	FMcpTunnelChannel(const FMcpTunnelChannel&) = delete;
	FMcpTunnelChannel& operator=(const FMcpTunnelChannel&) = delete;

	/** Takes the server context (OpenSSL counts the reference); false when no TLS state could be made. */
	bool Start(ssl_ctx_st* Context);

	/** Bytes the visitor sent: TLS records. */
	void FromVisitor(TArrayView<const uint8> Data);
	/** The visitor will send nothing more: what it sent still reaches the door, then the door's write side is shut. */
	void VisitorEnded() { bVisitorEnded = true; }

	/** Moves what is ready in both directions; true when anything moved. */
	bool Step(double Now);

	/** Takes the TLS bytes ready for the visitor. */
	void TakeForVisitor(TArray<uint8>& Out);

	/** The bridge connection id. */
	const uint32 Conn;
	/** Set once the channel failed: the reset code to send, after which the channel is dropped. */
	FString ResetCode;
	/** Set once the door closed its side and the TLS close was queued: send what is left, then end, then drop. */
	bool bEnded = false;

private:
	void FailWith(const TCHAR* Code) { ResetCode = Code; }
	bool Handshake();
	bool ReadVisitor();
	bool WriteDoor();
	bool ReadDoor();
	void DrainCipher();

	const int32 DoorPort;
	const double OpenedAt;
	ssl_st* Ssl = nullptr;
	bio_st* In = nullptr;   // owned by Ssl
	bio_st* Out = nullptr;  // owned by Ssl
	FSocket* Door = nullptr;
	bool bHandshaken = false;
	bool bVisitorEnded = false;
	bool bDoorWriteShut = false;
	TArray<uint8> ToDoor;
	TArray<uint8> ToVisitor;
};
