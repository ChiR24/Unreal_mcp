#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "HAL/Runnable.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#include <atomic>

class FMcpTunnelChannel;
class FMcpTunnelWebSocket;
class FRunnableThread;
class FJsonObject;

/** What the built-in tunnel is doing, for the settings and the remote access tools. */
struct FMcpTunnelStatus
{
	FString State = TEXT("off"); // off, starting, waiting for certificate, connecting, online, reconnecting, failed
	FString Origin;              // https://<route>.<tunnel host> once known
	FString Error;               // the last failure, kept until the tunnel is online again
	int32 Connections = 0;
};

/**
 * The built-in OpenTunnel client (docs/protocol.md of anomalyco/opentunnel): a public https address for this editor
 * with nothing to install or host. It provisions a tunnel once (its key and certificate stay in Saved/MCP/tunnel),
 * attaches one random route of it, and ends each visitor's TLS here (FMcpTunnelChannel), handing the plain HTTP to the
 * remote door. The route is a long random label under the tunnel's wildcard certificate, so the address is not in the
 * certificate logs that list tunnel hostnames. Its own thread does all of it; nothing waits for the game thread.
 */
class FMcpTunnel : public FRunnable
{
public:
	/** Api: the tunnel server's origin. DoorPort: where the remote door listens now (0 while it does not). */
	FMcpTunnel(const FString& InApi, TFunction<int32()> InDoorPort);
	virtual ~FMcpTunnel() override;

	const FString& GetApi() const { return Api; }
	/** Whether its thread started; one that did not does nothing. */
	bool IsRunning() const { return Thread != nullptr; }

	virtual uint32 Run() override;
	virtual void Stop() override { bStopping.store(true); }

	/** The tunnel's state now (one tunnel runs at a time). */
	static FMcpTunnelStatus GetStatus();

private:
	enum class EEnd : uint8 { Retry, Reprovision, Stop };

	/** One bridge session: attach, then serve until it closes; bOutAttached says whether it got that far. */
	EEnd RunSession(FString& OutError, bool& bOutAttached);
	void OnControl(const FString& Text, EEnd& OutEnd, FString& OutError, bool& bOutAttached);
	void OnData(TArrayView<const uint8> Frame);
	void OpenChannel(const FJsonObject& Message);
	/** Steps every channel and sends what each has; false once the bridge failed. */
	bool PumpChannels(double Now, bool& bOutMoved);
	/** Sends end, or reset with Code, for a connection. */
	bool SendControl(const FString& Type, uint32 Conn, const FString& Code = FString());
	void CloseChannels();
	/** Applies a finished renewal of this identity, and starts the next check when it is due. */
	void KeepCertificate(double Now);
	/** Ends the renewal in flight and waits for it, so it can change neither the identity nor its files after this. */
	void StopCertificateCheck();
	bool Sleep(double Seconds) const;
	void SetState(const FString& State, const FString& Error = FString());
	static void SetConnections(int32 Count);

	const FString Api;
	TFunction<int32()> DoorPort;
	FRunnableThread* Thread = nullptr;
	std::atomic<bool> bStopping{ false };

	FMcpTunnelIdentity Identity;
	FString Route;
	ssl_ctx_st* Context = nullptr;
	double NextCertificateCheck = 0.0;
	TFuture<FMcpTunnelIdentity> CertificateCheck;
	/** Stops the renewal in flight; each identity's renewals get a flag of their own (StopCertificateCheck). */
	TSharedRef<std::atomic<bool>> CheckStop = MakeShared<std::atomic<bool>>(false);
	TUniquePtr<FMcpTunnelWebSocket> Socket;
	TMap<uint32, TUniquePtr<FMcpTunnelChannel>> Channels;
	double LastHeard = 0.0;
	double NextPing = 0.0;
	double HeartbeatSeconds = 30.0;
	double IdleSeconds = 90.0;
};
