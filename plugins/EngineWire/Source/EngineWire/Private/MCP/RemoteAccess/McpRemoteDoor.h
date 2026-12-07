#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"

#include <atomic>

class FMcpTunnel;
class FRunnableThread;
class FSocket;
struct FMcpRemoteConfig;

/** The remote door: a second listener, on 127.0.0.1 at the Remote Access Port, for the tunnel to forward to. It only
 *  accepts: each connection goes to OnClient, which the native transport serves as a remote one. It listens only while
 *  remote access is on and usable, and follows the port when the setting changes. It also runs the built-in tunnel
 *  while the configuration asks for it. */
class FMcpRemoteDoor : public FRunnable
{
public:
	explicit FMcpRemoteDoor(TFunction<void(FSocket*)> InOnClient);
	virtual ~FMcpRemoteDoor() override;

	/** Opens, moves or closes the listener to match the configuration now; the keepalive loop calls it each second. */
	void Sync();
	/** Closes the listener and waits for its thread to end. */
	void Close();
	/** The port it listens on; 0 when closed. */
	int32 GetPort() const { return BoundPort.load(); }
	/** Why it is not listening although remote access is asked for; empty otherwise. */
	FString GetProblem() const;

	virtual uint32 Run() override;
	virtual void Stop() override { bStopping.store(true); }

private:
	void CloseLocked();
	void SyncTunnel(const FMcpRemoteConfig& Config);

	TFunction<void(FSocket*)> OnClient;
	TUniquePtr<FMcpTunnel> Tunnel;   // touched only by Sync and the destructor
	mutable FCriticalSection Mutex;
	FSocket* ListenSocket = nullptr;
	FRunnableThread* Thread = nullptr;
	std::atomic<bool> bStopping{ false };
	std::atomic<int32> BoundPort{ 0 };
	FString Problem;
	int32 FailedPort = 0;
	double RetryAt = 0.0;
};
