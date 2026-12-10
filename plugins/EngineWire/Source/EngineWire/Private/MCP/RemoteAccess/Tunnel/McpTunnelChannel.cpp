#include "MCP/RemoteAccess/Tunnel/McpTunnelChannel.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#if WITH_SSL
#define UI OSSL_UI
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <openssl/err.h>
#include <openssl/ssl.h>
#undef UI
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif
#endif

namespace
{
// A door that stops reading holds no more than this of the visitor's bytes before the connection is given up.
constexpr int32 MaxHeldForDoor = 8 * 1024 * 1024;
// A visitor that has not finished the TLS handshake by then is dropped (it holds a slot of the bridge).
constexpr double TunnelHandshakeSeconds = 15.0;
}

FMcpTunnelChannel::FMcpTunnelChannel(uint32 InConn, int32 InDoorPort)
	: Conn(InConn)
	, DoorPort(InDoorPort)
	, OpenedAt(FPlatformTime::Seconds())
{
}

FMcpTunnelChannel::~FMcpTunnelChannel()
{
#if WITH_SSL
	if (Ssl)
	{
		SSL_free(Ssl);
	}
#endif
	if (Door)
	{
		Door->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Door);
	}
}

bool FMcpTunnelChannel::Start(ssl_ctx_st* Context)
{
#if WITH_SSL
	Ssl = Context ? SSL_new(Context) : nullptr;
	In = Ssl ? BIO_new(BIO_s_mem()) : nullptr;
	Out = In ? BIO_new(BIO_s_mem()) : nullptr;
	if (!Out)
	{
		if (In)
		{
			BIO_free(In);
		}
		In = nullptr;
		return false;
	}
	BIO_set_mem_eof_return(In, -1);
	SSL_set_bio(Ssl, In, Out);
	SSL_set_accept_state(Ssl);
	return true;
#else
	return false;
#endif
}

void FMcpTunnelChannel::FromVisitor(TArrayView<const uint8> Data)
{
#if WITH_SSL
	if (Ssl && ResetCode.IsEmpty() && Data.Num() > 0 && BIO_write(In, Data.GetData(), Data.Num()) != Data.Num())
	{
		FailWith(TEXT("upstream_io_error"));
	}
#endif
}

void FMcpTunnelChannel::TakeForVisitor(TArray<uint8>& Outgoing)
{
	DrainCipher();
	Outgoing = MoveTemp(ToVisitor);
	ToVisitor.Reset();
}

bool FMcpTunnelChannel::Step(double Now)
{
	if (!ResetCode.IsEmpty() || bEnded || !Ssl)
	{
		return false;
	}
	if (!bHandshaken && Now - OpenedAt > TunnelHandshakeSeconds)
	{
		FailWith(TEXT("upstream_io_error"));
		return false;
	}
	bool bMoved = !bHandshaken && Handshake();
	if (bHandshaken && ResetCode.IsEmpty())
	{
		bMoved |= ReadVisitor();
		bMoved |= WriteDoor();
		bMoved |= ReadDoor();
	}
	DrainCipher();
	return bMoved;
}

bool FMcpTunnelChannel::Handshake()
{
#if WITH_SSL
	ERR_clear_error();
	const int32 Result = SSL_do_handshake(Ssl);
	if (Result != 1)
	{
		const int32 Error = SSL_get_error(Ssl, Result);
		if (Error != SSL_ERROR_WANT_READ && Error != SSL_ERROR_WANT_WRITE)
		{
			FailWith(TEXT("upstream_io_error"));
		}
		return false;
	}
	bHandshaken = true;
	// The door is reached only once the visitor completed TLS for this hostname: a scanner that never does reaches
	// nothing on this machine.
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedPtr<FInternetAddr> Address;
	if (Sockets)
	{
		Address = Sockets->CreateInternetAddr();
	}
	bool bValidIp = false;
	if (Address.IsValid() && DoorPort > 0)
	{
		Address->SetIp(TEXT("127.0.0.1"), bValidIp);
		Address->SetPort(DoorPort);
	}
	Door = bValidIp ? Sockets->CreateSocket(NAME_Stream, TEXT("McpTunnelDoor"), Address->GetProtocolType()) : nullptr;
	// A loopback connect is answered at once (taken into the listen backlog, or refused), so it may block.
	if (!Door || !Door->Connect(*Address) || !Door->SetNonBlocking(true))
	{
		FailWith(TEXT("upstream_connect_failed"));
		return false;
	}
	Door->SetNoDelay(true);
	return true;
#else
	return false;
#endif
}

bool FMcpTunnelChannel::ReadVisitor()
{
#if WITH_SSL
	bool bMoved = false;
	uint8 Buffer[16384];
	// Reads until OpenSSL holds no whole record and no plaintext, also once the visitor has ended: the relay can send the
	// last data and the end in one read, and every byte must reach the door before its write side is shut.
	while (ResetCode.IsEmpty())
	{
		ERR_clear_error();
		const int32 Read = SSL_read(Ssl, Buffer, sizeof(Buffer));
		if (Read > 0)
		{
			ToDoor.Append(Buffer, Read);
			bMoved = true;
			if (ToDoor.Num() > MaxHeldForDoor)
			{
				FailWith(TEXT("upstream_io_error"));
			}
			continue;
		}
		const int32 Error = SSL_get_error(Ssl, Read);
		if (Error == SSL_ERROR_ZERO_RETURN)
		{
			bVisitorEnded = true;
		}
		else if (Error != SSL_ERROR_WANT_READ && Error != SSL_ERROR_WANT_WRITE)
		{
			FailWith(TEXT("upstream_io_error"));
		}
		break;
	}
	return bMoved;
#else
	return false;
#endif
}

bool FMcpTunnelChannel::WriteDoor()
{
	bool bMoved = false;
	while (ToDoor.Num() > 0)
	{
		int32 Sent = 0;
		if (!Door->Send(ToDoor.GetData(), ToDoor.Num(), Sent))
		{
			const ESocketErrors Error = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLastErrorCode();
			if (Error != SE_EWOULDBLOCK && Error != SE_TRY_AGAIN)
			{
				FailWith(TEXT("upstream_io_error"));
			}
			break;
		}
		if (Sent <= 0)
		{
			break;
		}
		ToDoor.RemoveAt(0, Sent, MCP_DISALLOW_SHRINKING);
		bMoved = true;
	}
	if (bVisitorEnded && ToDoor.Num() == 0 && !bDoorWriteShut && ResetCode.IsEmpty())
	{
		// The door hears the end of the request only from a shutdown that went through; shutdown has no error worth
		// trying again, so a failed one resets the visitor rather than leave the door waiting.
		if (Door->Shutdown(ESocketShutdownMode::Write))
		{
			bDoorWriteShut = true;
		}
		else
		{
			FailWith(TEXT("upstream_io_error"));
		}
	}
	return bMoved;
}

bool FMcpTunnelChannel::ReadDoor()
{
#if WITH_SSL
	bool bMoved = false;
	uint8 Buffer[16384];
	while (ResetCode.IsEmpty() && ToVisitor.Num() < 1024 * 1024)
	{
		int32 Read = 0;
		// Non-blocking: true with nothing read is "no data yet"; false is the door's close (or a failure, the same end).
		if (!Door->Recv(Buffer, sizeof(Buffer), Read))
		{
			SSL_shutdown(Ssl);
			bEnded = true;
			return true;
		}
		if (Read <= 0)
		{
			break;
		}
		ERR_clear_error();
		if (SSL_write(Ssl, Buffer, Read) != Read)
		{
			FailWith(TEXT("upstream_io_error"));
			break;
		}
		DrainCipher();
		bMoved = true;
	}
	return bMoved;
#else
	return false;
#endif
}

void FMcpTunnelChannel::DrainCipher()
{
#if WITH_SSL
	if (!Out)
	{
		return;
	}
	for (int32 Pending = BIO_pending(Out); Pending > 0; Pending = BIO_pending(Out))
	{
		const int32 Start = ToVisitor.Num();
		ToVisitor.AddUninitialized(Pending);
		const int32 Read = BIO_read(Out, ToVisitor.GetData() + Start, Pending);
		ToVisitor.SetNum(Start + FMath::Max(Read, 0), MCP_DISALLOW_SHRINKING);
		if (Read <= 0)
		{
			break;
		}
	}
#endif
}
