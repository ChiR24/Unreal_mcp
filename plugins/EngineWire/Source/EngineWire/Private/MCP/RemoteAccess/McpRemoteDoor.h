#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"

#include <atomic>

class FMcpTunnel;
class FMcpTunnelEnding;
class FRunnableThread;
class FSocket;
struct FMcpRemoteConfig;

/** What the remote door is doing, for get_remote_access and Tools > Connect AI Apps. One door runs at a time. */
struct FMcpRemoteDoorStatus
{
	bool bRunning = false;   // a door exists: native MCP serves in this editor
	int32 Port = 0;          // where it listens; 0 while it does not
	FString Problem;         // why it could not listen; it tries again after a wait, at once after a settings edit
};

/** The remote door: a second listener, on 127.0.0.1 at the Remote Access Port, for the tunnel to forward to. It only
 *  accepts: each connection goes to OnClient, which the native transport serves as a remote one. It listens only while
 *  remote access is on and usable, and follows the port when the setting changes. It also runs the built-in tunnel
 *  while the configuration asks for it. */
class FMcpRemoteDoor : public FRunnable
{
public:
	explicit FMcpRemoteDoor(TFunction<void(FSocket*)> InOnClient);
	virtual ~FMcpRemoteDoor() override;

	/** Opens, moves or closes the listener to match the configuration now; the keepalive loop calls it each second and
	 *  it never waits for the tunnel. */
	void Sync();
	/** Closes the listener and waits for its thread to end. */
	void Close();
	/** The port it listens on; 0 when closed. */
	int32 GetPort() const { return BoundPort.load(); }
	/** The door's state now; bRunning is false while no door exists. */
	static FMcpRemoteDoorStatus GetStatus();

	virtual uint32 Run() override;
	virtual void Stop() override { bStopping.store(true); }

private:
	void CloseLocked();
	void FailLocked(int32 Port, int64 Edits, const FString& Why);
	void PublishLocked() const;
	void SyncTunnel(const FMcpRemoteConfig& Config, double Now);
	void EndTunnel();
	/** Whether the tunnel ended last has finished ending; with bWait, waits until it has. */
	bool TunnelEnded(bool bWait);

	TFunction<void(FSocket*)> OnClient;
	// The tunnel members are touched only by Sync and the destructor.
	TUniquePtr<FMcpTunnel> Tunnel;
	TUniquePtr<FMcpTunnelEnding> Ending;   // a tunnel being ended on EndingThread; it reads this door's port meanwhile
	FRunnableThread* EndingThread = nullptr;
	int64 TunnelEdits = 0;
	double TunnelRetryAt = 0.0;
	mutable FCriticalSection Mutex;
	FSocket* ListenSocket = nullptr;
	FRunnableThread* Thread = nullptr;
	std::atomic<bool> bStopping{ false };
	std::atomic<int32> BoundPort{ 0 };
	FString Problem;
	int32 FailedPort = 0;
	int64 FailedEdits = 0;
	double RetryAt = 0.0;
};
