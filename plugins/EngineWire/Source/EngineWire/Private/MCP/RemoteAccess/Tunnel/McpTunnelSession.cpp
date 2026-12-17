#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelChannel.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelWebSocket.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelWire.h"

// The bridge session of the built-in tunnel (docs/protocol.md "Bridge"): attach, control messages, heartbeats, and the
// data frames of each public connection.

FMcpTunnel::EEnd FMcpTunnel::RunSession(FString& OutError, bool& bOutAttached)
{
	Socket = MakeUnique<FMcpTunnelWebSocket>();
	FString Authority = Api;
	Authority.RemoveFromStart(TEXT("https://"));
	if (!Socket->Connect(Authority, FString::Printf(TEXT("/api/tunnel/%s/connect"), *Identity.Id), TEXT("opentunnel"), OutError))
	{
		return EEnd::Retry;
	}
	const TSharedRef<FJsonObject> Client = MakeShared<FJsonObject>();
	Client->SetStringField(TEXT("version"), TEXT("enginewire"));
	Client->SetNumberField(TEXT("max_conns"), FMcpTunnelChannel::MaxChannels);
	const TSharedRef<FJsonObject> Message = MakeShared<FJsonObject>();
	Message->SetStringField(TEXT("type"), TEXT("attach"));
	Message->SetStringField(TEXT("token"), Identity.Token);
	Message->SetStringField(TEXT("transport"), TEXT("ws"));
	TArray<TSharedPtr<FJsonValue>> Routes;
	Routes.Add(MakeShared<FJsonValueString>(Identity.Route));
	Message->SetArrayField(TEXT("routes"), Routes);
	Message->SetObjectField(TEXT("client"), Client);
	const FString Attach = McpRemoteHttp::JsonText(Message);
	if (!Socket->SendText(Attach))
	{
		OutError = TEXT("could not send the attach");
		return EEnd::Retry;
	}
	const double AttachBy = FPlatformTime::Seconds() + 10.0;
	LastHeard = FPlatformTime::Seconds();
	EEnd End = EEnd::Retry;
	bool bDone = false;
	int32 QuietSpins = 0;
	while (!bStopping.load() && !bDone)
	{
		// Open connections are served promptly; an idle bridge waits on its socket.
		const double Wait = Channels.Num() == 0 ? 0.1 : 0.001 * (1 << FMath::Min(QuietSpins, 4));
		const bool bOpen = Socket->Pump(Wait,
			[&](const FString& Text) { LastHeard = FPlatformTime::Seconds(); OnControl(Text, End, OutError, bOutAttached); bDone |= !OutError.IsEmpty(); },
			[&](TArrayView<const uint8> Frame) { LastHeard = FPlatformTime::Seconds(); OnData(Frame); });
		if (!bOpen || bDone)
		{
			OutError = OutError.IsEmpty() ? Socket->CloseReason : OutError;
			return End;
		}
		const double Now = FPlatformTime::Seconds();
		if (!bOutAttached && Now > AttachBy)
		{
			OutError = TEXT("the tunnel server did not answer the attach");
			return EEnd::Retry;
		}
		if (bOutAttached && Now - LastHeard > IdleSeconds)
		{
			OutError = TEXT("the tunnel server stopped answering");
			return EEnd::Retry;
		}
		if (bOutAttached && Now >= NextPing)
		{
			NextPing = Now + HeartbeatSeconds;
			Socket->SendText(FString::Printf(TEXT("{\"type\":\"ping\",\"time_sent\":%lld}"), FDateTime::UtcNow().ToUnixTimestamp() * 1000));
		}
		bool bMoved = false;
		if (!PumpChannels(Now, bMoved))
		{
			OutError = TEXT("could not send to the tunnel server");
			return EEnd::Retry;
		}
		QuietSpins = bMoved ? 0 : QuietSpins + 1;
		KeepCertificate(Now);
		if (Identity.HasExpired(FDateTime::UtcNow()))
		{
			OutError = TEXT("the tunnel's certificate expired and no renewal came");
			return EEnd::Retry;
		}
	}
	return bDone ? End : EEnd::Stop;
}

void FMcpTunnel::OnControl(const FString& Text, EEnd& OutEnd, FString& OutError, bool& bOutAttached)
{
	const TSharedPtr<FJsonObject> Message = McpRemoteHttp::ParseJsonObject(Text);
	const FString Type = Message.IsValid() ? McpRemoteHttp::Str(*Message, TEXT("type")) : FString();
	double Number = 0.0;
	int64 TimeSent = 0;
	uint32 Conn = 0;
	TUniquePtr<FMcpTunnelChannel>* Channel = Message.IsValid() && McpTunnelWire::ConnId(*Message, Conn) ? Channels.Find(Conn) : nullptr;
	if (Type == TEXT("attached") && !bOutAttached)
	{
		bOutAttached = true;
		HeartbeatSeconds = FMath::Max(Message->TryGetNumberField(TEXT("heartbeat_ms"), Number) ? Number : 30000.0, 1000.0) / 1000.0;
		IdleSeconds = FMath::Max(Message->TryGetNumberField(TEXT("idle_timeout_ms"), Number) ? Number : 90000.0, 5000.0) / 1000.0;
		NextPing = FPlatformTime::Seconds() + HeartbeatSeconds;
		SetState(TEXT("online"));
	}
	else if (Type == TEXT("attach_error") && !bOutAttached)
	{
		const FString Code = McpRemoteHttp::Str(*Message, TEXT("code"));
		OutError = TEXT("the tunnel server refused the attach: ") + (Code.IsEmpty() ? TEXT("no reason") : Code.Left(64));
		OutEnd = Code == TEXT("bad_token") ? EEnd::Reprovision : EEnd::Retry;
		NextCertificateCheck = Code == TEXT("cert_not_ready") ? 0.0 : NextCertificateCheck;
	}
	else if (Type == TEXT("drain"))
	{
		OutError = TEXT("the tunnel server is moving this bridge: ") + McpRemoteHttp::Str(*Message, TEXT("reason")).Left(100);
	}
	else if (Type == TEXT("ping") && McpTunnelWire::WholeNumber(*Message, TEXT("time_sent"), TimeSent))
	{
		Socket->SendText(FString::Printf(TEXT("{\"type\":\"pong\",\"time_sent\":%lld}"), TimeSent));
	}
	else if (Type == TEXT("open") && bOutAttached)
	{
		OpenChannel(*Message);
	}
	else if (Type == TEXT("end") && Channel)
	{
		(*Channel)->VisitorEnded();
	}
	else if (Type == TEXT("reset") && Channel)
	{
		Channels.Remove(Conn);
		SetConnections(Channels.Num());
	}
}

void FMcpTunnel::OnData(TArrayView<const uint8> Frame)
{
	if (Frame.Num() < 4)
	{
		return;
	}
	const uint32 Conn = (static_cast<uint32>(Frame[0]) << 24) | (static_cast<uint32>(Frame[1]) << 16) | (static_cast<uint32>(Frame[2]) << 8) | Frame[3];
	if (TUniquePtr<FMcpTunnelChannel>* Channel = Channels.Find(Conn))
	{
		(*Channel)->FromVisitor(Frame.Slice(4, Frame.Num() - 4));
	}
}

void FMcpTunnel::OpenChannel(const FJsonObject& Message)
{
	uint32 Conn = 0;
	if (!McpTunnelWire::ConnId(Message, Conn))
	{
		return;
	}
	// The route is claimed by name, so the server sends only its visitors; the SNI is checked all the same.
	const FString Sni = McpRemoteHttp::Str(Message, TEXT("sni")).ToLower();
	if (Sni != Identity.Route + TEXT(".") + Identity.Hostname)
	{
		SendControl(TEXT("reset"), Conn, TEXT("unknown_route"));
		return;
	}
	if (Channels.Num() >= FMcpTunnelChannel::MaxChannels && !Channels.Contains(Conn))
	{
		SendControl(TEXT("reset"), Conn, TEXT("too_many_connections"));
		return;
	}
	TUniquePtr<FMcpTunnelChannel> Channel = MakeUnique<FMcpTunnelChannel>(Conn, DoorPort());
	if (!Channel->Start(Context))
	{
		SendControl(TEXT("reset"), Conn, TEXT("upstream_io_error"));
		return;
	}
	Channels.Add(Conn, MoveTemp(Channel));
	SetConnections(Channels.Num());
}

bool FMcpTunnel::SendControl(const FString& Type, uint32 Conn, const FString& Code)
{
	return Socket && Socket->SendText(Code.IsEmpty() ? FString::Printf(TEXT("{\"type\":\"%s\",\"conn\":%u}"), *Type, Conn)
		: FString::Printf(TEXT("{\"type\":\"%s\",\"conn\":%u,\"code\":\"%s\"}"), *Type, Conn, *Code));
}

bool FMcpTunnel::PumpChannels(double Now, bool& bOutMoved)
{
	const int32 Before = Channels.Num();
	TArray<uint8> Outgoing;
	TArray<uint8> Frame;
	for (auto It = Channels.CreateIterator(); It; ++It)
	{
		FMcpTunnelChannel& Channel = *It->Value;
		bOutMoved |= Channel.Step(Now);
		Channel.TakeForVisitor(Outgoing);
		// docs/protocol.md "Frames": a u32 connection id, big-endian, then at most 32 KiB of the connection's bytes.
		for (int32 At = 0; At < Outgoing.Num(); At += FMcpTunnelChannel::MaxPayload)
		{
			const int32 Size = FMath::Min(FMcpTunnelChannel::MaxPayload, Outgoing.Num() - At);
			const uint32 Conn = Channel.Conn;
			Frame.Reset();
			Frame.Append({ static_cast<uint8>(Conn >> 24), static_cast<uint8>(Conn >> 16), static_cast<uint8>(Conn >> 8), static_cast<uint8>(Conn) });
			Frame.Append(Outgoing.GetData() + At, Size);
			if (!Socket->SendBinary(Frame.GetData(), Frame.Num()))
			{
				return false;
			}
			bOutMoved = true;
		}
		if (Channel.ResetCode.IsEmpty() && !Channel.bEnded)
		{
			continue;
		}
		// The channel goes once the relay was told; a failed send ends the bridge, as for data.
		if (!SendControl(Channel.ResetCode.IsEmpty() ? TEXT("end") : TEXT("reset"), Channel.Conn, Channel.ResetCode))
		{
			return false;
		}
		It.RemoveCurrent();
	}
	if (Before != Channels.Num())
	{
		SetConnections(Channels.Num());
	}
	return true;
}

void FMcpTunnel::CloseChannels()
{
	Channels.Reset();
	SetConnections(0);
}
