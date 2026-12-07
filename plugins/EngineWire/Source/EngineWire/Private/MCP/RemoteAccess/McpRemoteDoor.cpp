#include "MCP/RemoteAccess/McpRemoteDoor.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
// The door scope of the request this thread handles: a pointer to a stack object, so the thread-local stays trivial.
thread_local McpRemoteDoor::FScope* GDoorScope = nullptr;
}

namespace McpRemoteDoor
{
FScope::FScope(bool bInRemote)
	: bRemote(bInRemote)
	, Previous(GDoorScope)
{
	GDoorScope = this;
}

FScope::~FScope()
{
	GDoorScope = Previous;
}

bool IsRemoteRequest()
{
	return GDoorScope && GDoorScope->bRemote;
}

void SetResource(const FString& Resource)
{
	if (GDoorScope)
	{
		GDoorScope->Resource = Resource;
	}
}

FString CurrentResource()
{
	return GDoorScope && GDoorScope->bRemote ? GDoorScope->Resource : FString();
}

void NoteAnswered(const FParsedHttpRequest& Request, int32 Status)
{
	// A connect link's code is a secret until it is spent: the path keeps only where it was, and no query is logged.
	FString Path = Request.Path.Left(256);
	const int32 Link = Path.Find(TEXT("/connect/"), ESearchCase::CaseSensitive);
	Path = Link == INDEX_NONE ? Path : Path.Left(Link + 9) + TEXT("...");
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: %s %s from the internet, answered %d"), *Request.Method.Left(16),
		*Path, Status);
}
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
	ListenSocket = bValidIp ? Sockets->CreateSocket(NAME_Stream, TEXT("McpRemoteDoor"), Address->GetProtocolType()) : nullptr;
	if (!ListenSocket || !ListenSocket->Bind(*Address) || !ListenSocket->Listen(16))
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
