#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"

#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelChannel.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelWebSocket.h"
#include "Misc/ScopeLock.h"

namespace
{
FCriticalSection GTunnelStatusMutex;
FMcpTunnelStatus GTunnelStatus;

// docs/protocol.md "Provisioning": a failed provision is tried again after a while, never in a tight loop (the hosted
// server limits tunnels per address).
constexpr double TunnelFirstProvisionWait = 15.0;
constexpr double TunnelLastProvisionWait = 300.0;

// The public address, for the status and for the remote access configuration (links, OAuth); empty withdraws it.
void PublishTunnelOrigin(const FString& Origin)
{
	{
		FScopeLock Lock(&GTunnelStatusMutex);
		GTunnelStatus.Origin = Origin;
	}
	McpRemoteConfig::SetTunnelOrigin(Origin);
}
}

FMcpTunnel::FMcpTunnel(const FString& InApi, TFunction<int32()> InDoorPort)
	: Api(InApi)
	, DoorPort(MoveTemp(InDoorPort))
{
	SetState(TEXT("starting"));
	Thread = FRunnableThread::Create(this, TEXT("McpTunnel"), 0, TPri_Normal);
	if (!Thread)
	{
		SetState(TEXT("failed"), TEXT("could not start the tunnel thread"));
	}
}

FMcpTunnel::~FMcpTunnel()
{
	Stop();
	if (Thread)
	{
		Thread->WaitForCompletion();
		delete Thread;
	}
	StopCertificateCheck();
	CloseChannels();
	Socket.Reset();
	McpTunnelKeys::FreeServerContext(Context);
	McpRemoteConfig::SetTunnelOrigin(FString());
	FScopeLock Lock(&GTunnelStatusMutex);
	GTunnelStatus = FMcpTunnelStatus();
}

FMcpTunnelStatus FMcpTunnel::GetStatus()
{
	FScopeLock Lock(&GTunnelStatusMutex);
	return GTunnelStatus;
}

void FMcpTunnel::SetState(const FString& State, const FString& Error)
{
	FScopeLock Lock(&GTunnelStatusMutex);
	if (GTunnelStatus.State != State || (!Error.IsEmpty() && GTunnelStatus.Error != Error))
	{
		UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access tunnel: %s%s%s"), *State, Error.IsEmpty() ? TEXT("") : TEXT(": "), *Error);
	}
	GTunnelStatus.State = State;
	GTunnelStatus.Error = State == TEXT("online") ? FString() : (Error.IsEmpty() ? GTunnelStatus.Error : Error);
}

void FMcpTunnel::SetConnections(int32 Count)
{
	FScopeLock Lock(&GTunnelStatusMutex);
	GTunnelStatus.Connections = Count;
}

bool FMcpTunnel::Sleep(double Seconds) const
{
	const double Until = FPlatformTime::Seconds() + Seconds;
	for (double Now = FPlatformTime::Seconds(); !bStopping.load() && Now < Until; Now = FPlatformTime::Seconds())
	{
		FPlatformProcess::Sleep(static_cast<float>(FMath::Min(0.1, Until - Now)));
	}
	return !bStopping.load();
}

uint32 FMcpTunnel::Run()
{
	double ProvisionWait = TunnelFirstProvisionWait;
	double Backoff = 0.25;
	double LastReprovision = -1.0e9;
	while (!bStopping.load())
	{
		FString Error;
		if (Context && Identity.HasExpired(FDateTime::UtcNow()))
		{
			// Never served once expired (as at start-up): the address is withdrawn, and the start below asks the server
			// for a newer certificate, or says the tunnel failed and tries again later.
			PublishTunnelOrigin(FString());
			StopCertificateCheck();
			McpTunnelKeys::FreeServerContext(Context);
			Context = nullptr;
		}
		if (!Context)
		{
			SetState(TEXT("starting"));
			const bool bReady = McpTunnelIdentity::LoadOrProvision(Api, Identity, Error, [this] { return bStopping.load(); });
			Context = bReady ? McpTunnelKeys::MakeServerContext(Identity, Error) : nullptr;
			if (!Context)
			{
				SetState(TEXT("failed"), Error);
				Sleep(ProvisionWait);
				ProvisionWait = FMath::Min(ProvisionWait * 2.0, TunnelLastProvisionWait);
				continue;
			}
			ProvisionWait = TunnelFirstProvisionWait;
			NextCertificateCheck = FPlatformTime::Seconds() + 12.0 * 3600.0;
			PublishTunnelOrigin(FString::Printf(TEXT("https://%s.%s"), *Identity.Route, *Identity.Hostname));
		}
		// Certificate upkeep runs between attach attempts as well as inside a session: a relay that refuses every attach
		// (cert_not_ready) never lets a session reach it. A renewal started after one attempt is applied before the next.
		KeepCertificate(FPlatformTime::Seconds());
		SetState(TEXT("connecting"));
		bool bAttached = false;
		const EEnd End = RunSession(Error, bAttached);
		CloseChannels();
		Socket.Reset();
		if (End == EEnd::Stop || bStopping.load())
		{
			break;
		}
		if (End == EEnd::Reprovision)
		{
			// bad_token: the server no longer knows this tunnel, so its address is withdrawn at once (a link made for it
			// could not reach this editor). A new tunnel has a new address, so apps sign in again.
			PublishTunnelOrigin(FString());
			StopCertificateCheck();
			const bool bRecently = FPlatformTime::Seconds() - LastReprovision < 600.0;
			SetState(TEXT("failed"), Error + (bRecently ? TEXT("; trying again in 10 minutes") : TEXT("; making a new tunnel")));
			if (bRecently && !Sleep(600.0))
			{
				break;
			}
			LastReprovision = FPlatformTime::Seconds();
			McpTunnelIdentity::Forget(Api);
			Identity = FMcpTunnelIdentity();
			McpTunnelKeys::FreeServerContext(Context);
			Context = nullptr;
			continue;
		}
		// docs/protocol.md "Reconnect": 250 ms doubling to 30 s with jitter, from the start again after an attach.
		Backoff = bAttached ? 0.25 : FMath::Min(Backoff * 2.0, 30.0);
		SetState(TEXT("reconnecting"), Error);
		KeepCertificate(FPlatformTime::Seconds());
		Sleep(FMath::FRandRange(Backoff / 2.0, Backoff));
	}
	return 0;
}

void FMcpTunnel::KeepCertificate(double Now)
{
	// docs/protocol.md "Renewal": the server renews; the client picks the new certificate up every 12 hours, or every
	// minute within 30 days of expiry, on a thread of its own so the bridge never waits for the API.
	if (CertificateCheck.IsValid() && CertificateCheck.IsReady())
	{
		FMcpTunnelIdentity Fresh = CertificateCheck.Get();
		CertificateCheck = TFuture<FMcpTunnelIdentity>();
		// Only a renewal of the identity in use replaces it, and only when its certificate or chain changed.
		const bool bRenewed = Fresh.Id == Identity.Id
			&& (Fresh.CertificatePem != Identity.CertificatePem || Fresh.ChainPem != Identity.ChainPem);
		FString Error;
		ssl_ctx_st* Renewed = bRenewed ? McpTunnelKeys::MakeServerContext(Fresh, Error) : nullptr;
		if (Renewed)
		{
			// Connections already open keep the context they started with (OpenSSL counts its references).
			McpTunnelKeys::FreeServerContext(Context);
			Context = Renewed;
			Identity = Fresh;
		}
	}
	if (CertificateCheck.IsValid() || Now < NextCertificateCheck)
	{
		return;
	}
	const bool bSoon = Identity.CertificateExpiry - FDateTime::UtcNow() < FTimespan::FromDays(30.0);
	NextCertificateCheck = Now + (bSoon ? 60.0 : 12.0 * 3600.0);
	TSharedRef<std::atomic<bool>> StopFlag = CheckStop;
	CertificateCheck = Async(EAsyncExecution::Thread, [ServerApi = Api, Copy = Identity, StopFlag]() mutable
	{
		FString State;
		McpTunnelIdentity::RefreshCertificate(ServerApi, Copy, State, [StopFlag] { return StopFlag->load(); });
		return Copy;
	});
}

void FMcpTunnel::StopCertificateCheck()
{
	CheckStop->store(true);
	if (CertificateCheck.IsValid())
	{
		CertificateCheck.Wait();
	}
	CertificateCheck = TFuture<FMcpTunnelIdentity>();
	// The next identity's renewals get a new flag: this one stays set, and each renewal it was handed to stops.
	CheckStop = MakeShared<std::atomic<bool>>(false);
}
