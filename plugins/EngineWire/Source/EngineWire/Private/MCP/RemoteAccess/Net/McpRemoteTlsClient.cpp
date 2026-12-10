#include "MCP/RemoteAccess/Net/McpRemoteTlsClient.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteAddress.h"
#include "Interfaces/ISslCertificateManager.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "SslModule.h"

#if WITH_SSL
#define UI OSSL_UI
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#undef UI
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif
#endif

FMcpTlsClient::~FMcpTlsClient()
{
	Close();
}

#if WITH_SSL
bool FMcpTlsClient::Connect(const FString& Host, int32 Port, bool bPublicOnly, FString& OutError)
{
	Close();
	Socket = McpRemoteAddress::Dial(Host, Port, bPublicOnly, OutError);
	Context = Socket ? SSL_CTX_new(TLS_client_method()) : nullptr;
	if (!Socket || !Context)
	{
		OutError = Socket ? TEXT("could not create a TLS context") : OutError;
		Close();
		return false;
	}
	SSL_CTX_set_min_proto_version(Context, TLS1_2_VERSION);
	SSL_CTX_set_verify(Context, SSL_VERIFY_PEER, nullptr);
	FSslModule::Get().GetCertificateManager().AddCertificatesToSslContext(Context);
	Ssl = SSL_new(Context);
	In = BIO_new(BIO_s_mem());
	Out = BIO_new(BIO_s_mem());
	if (!Ssl || !In || !Out)
	{
		BIO_free(In);  // not yet the session's: freed here (BIO_free takes null)
		BIO_free(Out);
		In = nullptr;
		Out = nullptr;
		OutError = TEXT("could not create the TLS session");
		Close();
		return false;
	}
	SSL_set_bio(Ssl, In, Out);
	const FTCHARToUTF8 HostUtf8(*Host);
	SSL_set_tlsext_host_name(Ssl, HostUtf8.Get());
	SSL_set1_host(Ssl, HostUtf8.Get());
	SSL_set_connect_state(Ssl);
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	for (int32 Step = 1; Step > 0;)
	{
		// OpenSSL reads its error queue to classify a result: empty before the call, nothing in between after it.
		ERR_clear_error();
		const int32 Result = SSL_do_handshake(Ssl);
		const int32 Error = SSL_get_error(Ssl, Result);
		if (FlushOut(Deadline) != EFlush::Sent)
		{
			break;
		}
		if (Error == SSL_ERROR_NONE)
		{
			if (SSL_get_verify_result(Ssl) == X509_V_OK)
			{
				return true;
			}
			break;
		}
		Step = AfterWant(Error, Deadline);
	}
	OutError = FString::Printf(TEXT("TLS with %s failed or its certificate did not verify"), *Host);
	Close();
	return false;
}

FMcpTlsClient::EFlush FMcpTlsClient::FlushOut(double Deadline)
{
	uint8 Buffer[16384];
	for (int32 Taken = BIO_read(Out, Buffer, sizeof(Buffer)); Taken > 0; Taken = BIO_read(Out, Buffer, sizeof(Buffer)))
	{
		Unsent.Append(Buffer, Taken);
	}
	while (Unsent.Num() > 0)
	{
		// Past the deadline the socket is still offered what it can take at once.
		const double Left = Deadline - FPlatformTime::Seconds();
		if (!Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(FMath::Clamp(Left, 0.0, 1.0))))
		{
			if (Left <= 0.0)
			{
				return EFlush::Pending;
			}
			continue;
		}
		int32 Sent = 0;
		if (!Socket->Send(Unsent.GetData(), Unsent.Num(), Sent) || Sent < 0)
		{
			bEnded = true;
			return EFlush::Failed;
		}
		Unsent.RemoveAt(0, Sent);
	}
	return EFlush::Sent;
}

// Moves what the socket has into OpenSSL: bytes moved, 0 when nothing came before Deadline, -1 when the peer closed.
int32 FMcpTlsClient::FillIn(double Deadline)
{
	uint8 Buffer[16384];
	do
	{
		const double Left = Deadline - FPlatformTime::Seconds();
		if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(FMath::Clamp(Left, 0.0, 0.25))))
		{
			continue;
		}
		int32 Read = 0;
		if (!Socket->Recv(Buffer, sizeof(Buffer), Read))
		{
			return -1;
		}
		if (Read > 0)   // a wake with nothing to read yet (would block) waits on
		{
			return BIO_write(In, Buffer, Read) == Read ? Read : -1;
		}
	} while (FPlatformTime::Seconds() < Deadline);
	return 0;
}

// What a TLS call that did not finish waits for: 1 when it may run again (the peer's bytes came in, or its own output
// went out), 0 when nothing came before Deadline, -1 when the connection ended or failed.
int32 FMcpTlsClient::AfterWant(int32 Error, double Deadline)
{
	if (Error == SSL_ERROR_WANT_WRITE)
	{
		return FPlatformTime::Seconds() < Deadline ? 1 : 0;
	}
	const int32 Filled = Error == SSL_ERROR_WANT_READ ? FillIn(Deadline) : -1;
	bClosedCleanly = Error == SSL_ERROR_ZERO_RETURN;
	bEnded = Filled < 0;
	return Filled > 0 ? 1 : Filled;
}

bool FMcpTlsClient::Write(const void* Data, int32 Size, double TimeoutSeconds)
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	const uint8* Bytes = static_cast<const uint8*>(Data);
	for (int32 Done = 0; IsOpen() && Done < Size;)
	{
		ERR_clear_error();
		const int32 Result = SSL_write(Ssl, Bytes + Done, Size - Done);
		const int32 Error = SSL_get_error(Ssl, Result);
		if (FlushOut(Deadline) != EFlush::Sent)
		{
			return false;
		}
		if (Error == SSL_ERROR_NONE)
		{
			Done += Result;
		}
		else if (AfterWant(Error, Deadline) <= 0)
		{
			return false;
		}
	}
	return IsOpen();
}

int32 FMcpTlsClient::Read(uint8* Buffer, int32 Size, double WaitSeconds)
{
	const double Deadline = FPlatformTime::Seconds() + WaitSeconds;
	while (IsOpen())
	{
		ERR_clear_error();
		const int32 Result = SSL_read(Ssl, Buffer, Size);
		const int32 Error = SSL_get_error(Ssl, Result);
		// What the read wrote (an alert, a key update) goes out within the same deadline; what the socket cannot take
		// yet stays in Unsent for the next call.
		if (FlushOut(Deadline) == EFlush::Failed)
		{
			return -1;
		}
		if (Error == SSL_ERROR_NONE)
		{
			return Result;
		}
		const int32 Step = AfterWant(Error, Deadline);
		if (Step <= 0)
		{
			return Step;
		}
	}
	return -1;
}

void FMcpTlsClient::Close()
{
	if (Ssl)
	{
		SSL_free(Ssl);  // frees In and Out with it
	}
	Ssl = nullptr;
	In = nullptr;
	Out = nullptr;
	Unsent.Reset();
	bEnded = false;
	bClosedCleanly = false;
	if (Context)
	{
		SSL_CTX_free(Context);
		Context = nullptr;
	}
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
		Socket = nullptr;
	}
	ERR_clear_error();
}
#else
bool FMcpTlsClient::Connect(const FString&, int32, bool, FString& OutError)
{
	OutError = TEXT("this editor was built without TLS");
	return false;
}
bool FMcpTlsClient::Write(const void*, int32, double) { return false; }
int32 FMcpTlsClient::Read(uint8*, int32, double) { return -1; }
void FMcpTlsClient::Close() {}
#endif
