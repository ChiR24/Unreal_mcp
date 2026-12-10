#pragma once

#include "CoreMinimal.h"

class FSocket;
struct ssl_st;
struct ssl_ctx_st;
struct bio_st;

/**
 * A TLS client connection over an FSocket, with OpenSSL working through memory BIOs so every read and write keeps
 * the caller's time limit (a socket handed to OpenSSL itself blocks with none). The certificate is verified against
 * the engine's CA bundle and the host name. Used for client documents (FetchJson) and the built-in tunnel's API and
 * bridge. One thread at a time.
 */
class FMcpTlsClient
{
public:
	FMcpTlsClient() = default;
	~FMcpTlsClient();
	FMcpTlsClient(const FMcpTlsClient&) = delete;
	FMcpTlsClient& operator=(const FMcpTlsClient&) = delete;

	/** Resolves Host, connects to it on Port (TLS 1.2 or later) and verifies its certificate. Every address the name
	 *  resolves to is checked first; then each is tried in turn, all within one deadline. With bPublicOnly, a host that
	 *  resolves to any address that is not globally reachable is refused (a URL anyone may name must not reach this
	 *  machine's network), and only an address checked is connected to. */
	bool Connect(const FString& Host, int32 Port, bool bPublicOnly, FString& OutError);

	/** Sends every byte, or fails, within TimeoutSeconds. */
	bool Write(const void* Data, int32 Size, double TimeoutSeconds = 10.0);

	/** Reads what arrives within WaitSeconds: the byte count, 0 when nothing came in time, -1 once the peer closed or the
	 *  connection failed. TLS output the read makes that the socket cannot take in that time is kept and sent first by
	 *  the next call. */
	int32 Read(uint8* Buffer, int32 Size, double WaitSeconds);

	/** Whether the peer ended the connection with a TLS close_notify, not a bare close or a failure. */
	bool ClosedCleanly() const { return bClosedCleanly; }

	void Close();
	bool IsOpen() const { return Ssl != nullptr && !bEnded; }

private:
	enum class EFlush : uint8
	{
		Sent,      // everything went out
		Pending,   // the deadline came first; the rest is kept in Unsent
		Failed,
	};

	EFlush FlushOut(double Deadline);
	int32 FillIn(double Deadline);
	int32 AfterWant(int32 Error, double Deadline);

	FSocket* Socket = nullptr;
	ssl_ctx_st* Context = nullptr;
	ssl_st* Ssl = nullptr;
	bio_st* In = nullptr;    // owned by Ssl once set
	bio_st* Out = nullptr;   // owned by Ssl once set
	TArray<uint8> Unsent;    // TLS output taken from Out that the socket has not taken yet
	bool bEnded = false;     // the peer closed or the connection failed: no TLS call runs on it again
	bool bClosedCleanly = false;
};
