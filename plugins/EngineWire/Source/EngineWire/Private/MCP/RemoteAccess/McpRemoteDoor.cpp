#include "MCP/RemoteAccess/McpRemoteDoor.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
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
}

FMcpRemoteDoor::~FMcpRemoteDoor()
{
	// The tunnel's connections dial this door: it goes first.
	Tunnel.Reset();
	Close();
}

FString FMcpRemoteDoor::GetProblem() const
{
	FScopeLock Lock(&Mutex);
	return Problem;
}

void FMcpRemoteDoor::SyncTunnel(const FMcpRemoteConfig& Config)
{
	if (Tunnel && (!Config.bTunnel || Tunnel->GetApi() != Config.TunnelApi))
	{
		Tunnel.Reset();
	}
	if (!Tunnel && Config.bTunnel)
	{
		Tunnel = MakeUnique<FMcpTunnel>(Config.TunnelApi, [this] { return GetPort(); });
	}
}

void FMcpRemoteDoor::Sync()
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	SyncTunnel(Config);
	const int32 Want = Config.bEnabled ? Config.Port : 0;
	FScopeLock Lock(&Mutex);
	if (Want == BoundPort.load() || (Want == FailedPort && FPlatformTime::Seconds() < RetryAt))
	{
		return;
	}
	CloseLocked();
	Problem.Reset();
	FailedPort = 0;
	if (Want == 0)
	{
		// Remote access was switched off: a link made before must not open the door when it is switched on again.
		McpRemoteStore::ClearLinks();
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
		CloseLocked();
		Problem = FString::Printf(TEXT("Could not listen on 127.0.0.1:%d (Remote Access Port); is another program using it?"), Want);
		FailedPort = Want;
		RetryAt = FPlatformTime::Seconds() + 10.0;
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("%s"), *Problem);
		return;
	}
	bStopping.store(false);
	BoundPort.store(Want);
	Thread = FRunnableThread::Create(this, TEXT("McpRemoteDoor"), 0, TPri_Normal);
	if (!Thread)
	{
		CloseLocked();
		Problem = TEXT("Could not start the remote access listener thread.");
		return;
	}
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: listening on 127.0.0.1:%d for %s"), Want, *Config.Origin);
}

void FMcpRemoteDoor::Close()
{
	FScopeLock Lock(&Mutex);
	CloseLocked();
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
