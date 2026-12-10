#include "MCP/RemoteAccess/McpRemoteDoor.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

/** Ends a tunnel on a thread of its own. Its destructor joins the tunnel's worker, which may be in a TLS handshake or a
 *  call to the tunnel server that runs out only at its own deadline; the keepalive loop goes on meanwhile. */
class FMcpTunnelEnding final : public FRunnable
{
public:
	explicit FMcpTunnelEnding(TUniquePtr<FMcpTunnel>&& InTunnel)
		: Tunnel(MoveTemp(InTunnel))
	{
	}

	virtual uint32 Run() override
	{
		Tunnel.Reset();
		bDone.store(true);
		return 0;
	}

	TUniquePtr<FMcpTunnel> Tunnel;
	std::atomic<bool> bDone{ false };
};

namespace
{
// A port the door could not listen on, or a thread that did not start, is tried again after this, or at once after a
// settings edit.
constexpr double DoorRetrySeconds = 10.0;

FCriticalSection GDoorStatusMutex;
FMcpRemoteDoorStatus GDoorStatus;

#if !PLATFORM_WINDOWS
	/** True when a program already listens on Address. The door reuses its address (which on Linux and Mac also lets a
	 *  second listener with the same option share the port), so it asks first: a second editor's door must not split
	 *  the tunnel's requests with this one. Nothing listening answers at once on loopback; a listener too busy to answer
	 *  within the wait is still a listener. */
	bool McpRemotePortHasListener(ISocketSubsystem& Sockets, const FInternetAddr& Address)
	{
		FSocket* Probe = Sockets.CreateSocket(NAME_Stream, TEXT("McpRemoteDoorProbe"), Address.GetProtocolType());
		if (!Probe)
		{
			return false;
		}
		Probe->SetNonBlocking(true);
		bool bListens = Probe->Connect(Address);
		if (bListens && Probe->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(500)))
		{
			uint8 Byte = 0;
			int32 Read = 0;
			bListens = Probe->Recv(&Byte, 1, Read);   // refused: an error; connected: nothing to read yet
		}
		Probe->Close();
		Sockets.DestroySocket(Probe);
		return bListens;
	}
#endif
}

FMcpRemoteDoor::FMcpRemoteDoor(TFunction<void(FSocket*)> InOnClient)
	: OnClient(MoveTemp(InOnClient))
{
	FScopeLock Lock(&Mutex);
	PublishLocked();
}

FMcpRemoteDoor::~FMcpRemoteDoor()
{
	// The tunnel's connections dial this door, and a tunnel still ending reads its port: both end first.
	Tunnel.Reset();
	TunnelEnded(true);
	Close();
	FScopeLock Lock(&GDoorStatusMutex);
	GDoorStatus = FMcpRemoteDoorStatus();
}

FMcpRemoteDoorStatus FMcpRemoteDoor::GetStatus()
{
	FScopeLock Lock(&GDoorStatusMutex);
	return GDoorStatus;
}

void FMcpRemoteDoor::PublishLocked() const
{
	FMcpRemoteDoorStatus Now;
	Now.bRunning = true;
	Now.Port = BoundPort.load();
	Now.Problem = Problem;
	FScopeLock Lock(&GDoorStatusMutex);
	GDoorStatus = MoveTemp(Now);
}

void FMcpRemoteDoor::SyncTunnel(const FMcpRemoteConfig& Config, double Now)
{
	// A tunnel whose thread did not start does nothing: it is replaced after the wait, or at once after a settings edit.
	const bool bStalled = Tunnel && !Tunnel->IsRunning() && (Now >= TunnelRetryAt || Config.Edits != TunnelEdits);
	if (Tunnel && (!Config.bTunnel || Tunnel->GetApi() != Config.TunnelApi || bStalled))
	{
		EndTunnel();
	}
	// One tunnel at a time: they share the tunnel's identity on disk, its address and its status, so the next starts
	// only once the last has ended.
	const bool bLastEnded = TunnelEnded(false);
	if (Tunnel || !Config.bTunnel || !bLastEnded)
	{
		return;
	}
	Tunnel = MakeUnique<FMcpTunnel>(Config.TunnelApi, [this] { return GetPort(); });
	TunnelEdits = Config.Edits;
	TunnelRetryAt = Now + DoorRetrySeconds;
}

void FMcpRemoteDoor::EndTunnel()
{
	// Its address is not this editor's from now on, although its worker may still be on its way out.
	McpRemoteConfig::SetTunnelOrigin(FString());
	if (!Tunnel->IsRunning())
	{
		Tunnel.Reset();   // no thread: nothing to wait for
		return;
	}
	// Stop only asks: the tunnel's loops, its provisioning and its waits see it. The joins happen on EndingThread.
	Tunnel->Stop();
	Ending = MakeUnique<FMcpTunnelEnding>(MoveTemp(Tunnel));
	EndingThread = FRunnableThread::Create(Ending.Get(), TEXT("McpTunnelEnding"), 0, TPri_BelowNormal);
	if (!EndingThread)
	{
		Ending->Run();   // no thread to spare: it ends here
	}
}

bool FMcpRemoteDoor::TunnelEnded(bool bWait)
{
	if (EndingThread && (bWait || Ending->bDone.load()))
	{
		EndingThread->WaitForCompletion();
		delete EndingThread;
		EndingThread = nullptr;
	}
	if (!EndingThread)
	{
		Ending.Reset();
	}
	return !Ending.IsValid();
}

void FMcpRemoteDoor::Sync()
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	const double Now = FPlatformTime::Seconds();
	SyncTunnel(Config, Now);
	const int32 Want = Config.bEnabled ? Config.Port : 0;
	FScopeLock Lock(&Mutex);
	ON_SCOPE_EXIT { PublishLocked(); };
	if (Want == 0 || Want != FailedPort || Config.Edits != FailedEdits)
	{
		// What failed is tried again at once on another port or after a settings edit, and forgotten when switched off.
		FailedPort = 0;
		Problem.Reset();
	}
	if (Want == BoundPort.load() || (FailedPort != 0 && Now < RetryAt))
	{
		return;
	}
	CloseLocked();
	Problem.Reset();
	FailedPort = 0;
	if (Want == 0)
	{
		return;
	}
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedPtr<FInternetAddr> Address;
	if (Sockets)
	{
		Address = Sockets->CreateInternetAddr();
	}
	bool bValidIp = false;
	if (Address.IsValid())
	{
		Address->SetIp(TEXT("127.0.0.1"), bValidIp);
		Address->SetPort(Want);
	}
	bool bTaken = false;
	ListenSocket = bValidIp ? Sockets->CreateSocket(NAME_Stream, TEXT("McpRemoteDoor"), Address->GetProtocolType()) : nullptr;
#if !PLATFORM_WINDOWS
	// The connections this door closed hold the port for about a minute after (TIME_WAIT): without reusing the address
	// the door could not listen again when switched off and on, or right after an editor restart. Windows needs no
	// reuse for that, and its SO_REUSEADDR would let a second program take a port in use.
	bTaken = ListenSocket && McpRemotePortHasListener(*Sockets, *Address);
	if (ListenSocket && !bTaken)
	{
		ListenSocket->SetReuseAddr(true);
	}
#endif
	if (!ListenSocket || bTaken || !ListenSocket->Bind(*Address) || !ListenSocket->Listen(16))
	{
		FailLocked(Want, Config.Edits,
			FString::Printf(TEXT("Could not listen on 127.0.0.1:%d (Remote Access Port); is another program using it?"), Want));
		return;
	}
	bStopping.store(false);
	BoundPort.store(Want);
	Thread = FRunnableThread::Create(this, TEXT("McpRemoteDoor"), 0, TPri_Normal);
	if (!Thread)
	{
		FailLocked(Want, Config.Edits, FString::Printf(TEXT("Could not start the thread that listens on 127.0.0.1:%d (Remote Access Port)."), Want));
		return;
	}
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: listening on 127.0.0.1:%d for %s"), Want, *Config.Origin);
}

void FMcpRemoteDoor::FailLocked(int32 Port, int64 Edits, const FString& Why)
{
	CloseLocked();
	Problem = Why;
	FailedPort = Port;
	FailedEdits = Edits;
	RetryAt = FPlatformTime::Seconds() + DoorRetrySeconds;
	UE_LOG(LogMcpRemoteAccess, Warning, TEXT("%s Trying again in %.0f s."), *Problem, DoorRetrySeconds);
}

void FMcpRemoteDoor::Close()
{
	FScopeLock Lock(&Mutex);
	CloseLocked();
	PublishLocked();
}

void FMcpRemoteDoor::CloseLocked()
{
	bStopping.store(true);
	if (Thread)
	{
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
		UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: stopped listening on 127.0.0.1:%d"), BoundPort.load());
	}
	if (ListenSocket)
	{
		ListenSocket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(ListenSocket);
		ListenSocket = nullptr;
	}
	BoundPort.store(0);
}

uint32 FMcpRemoteDoor::Run()
{
	while (!bStopping.load())
	{
		bool bPending = false;
		if (!ListenSocket->WaitForPendingConnection(bPending, FTimespan::FromMilliseconds(250)))
		{
			FPlatformProcess::Sleep(0.05f);
			continue;
		}
		FSocket* Client = bPending ? ListenSocket->Accept(TEXT("McpRemoteClient")) : nullptr;
		if (!Client)
		{
			continue;
		}
		if (bStopping.load())
		{
			Client->Close();
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Client);
			break;
		}
		Client->SetNoDelay(true);
		OnClient(Client);
	}
	return 0;
}
