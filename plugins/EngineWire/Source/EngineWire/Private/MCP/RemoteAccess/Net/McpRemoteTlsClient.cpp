#include "MCP/RemoteAccess/Net/McpRemoteTlsClient.h"

#include "HAL/PlatformTime.h"
#include "IPAddress.h"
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

bool FMcpTlsClient::IsPublicAddress(const TArray<uint8>& Raw)
{
	if (Raw.Num() == 16)
	{
		if (FMemory::Memcmp(Raw.GetData(), "\0\0\0\0\0\0\0\0\0\0\xff\xff", 12) == 0)
		{
			return IsPublicAddress(TArray<uint8>(Raw.GetData() + 12, 4));
		}
		// Global unicast 2000::/3 only, without the documentation prefix 2001:db8::/32.
		return (Raw[0] & 0xE0) == 0x20 && !(Raw[0] == 0x20 && Raw[1] == 0x01 && Raw[2] == 0x0d && Raw[3] == 0xb8);
	}
	if (Raw.Num() != 4)
	{
		return false;
	}
	const uint8 A = Raw[0], B = Raw[1];
	return !(A == 0 || A == 10 || A == 127 || A >= 224 || (A == 100 && (B & 0xC0) == 64) || (A == 169 && B == 254)
		|| (A == 172 && (B & 0xF0) == 16) || (A == 192 && B == 168) || (A == 192 && B == 0 && Raw[2] == 0)
		|| (A == 198 && (B & 0xFE) == 18));
}

#if WITH_SSL
bool FMcpTlsClient::Connect(const FString& Host, int32 Port, bool bPublicOnly, FString& OutError)
{
	Close();
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const FAddressInfoResult Resolved = Sockets ? Sockets->GetAddressInfo(*Host, nullptr, EAddressInfoFlags::Default, NAME_None)
		: FAddressInfoResult(nullptr, nullptr);
	TSharedPtr<FInternetAddr> Target;
	for (const FAddressInfoResultData& Result : Resolved.Results)
	{
		if (bPublicOnly && !IsPublicAddress(Result.Address->GetRawIp()))
		{
			OutError = FString::Printf(TEXT("%s resolves to a non-public address"), *Host);
			return false;
		}
		Target = Target.IsValid() ? Target : Result.Address->Clone();
	}
	if (!Target.IsValid())
	{
		OutError = FString::Printf(TEXT("%s does not resolve"), *Host);
		return false;
	}
	Target->SetPort(Port);
	Socket = Sockets->CreateSocket(NAME_Stream, TEXT("McpTlsClient"), Target->GetProtocolType());
	Context = SSL_CTX_new(TLS_client_method());
	if (!Socket || !Context)
	{
		OutError = TEXT("could not create a socket or TLS context");
		Close();
		return false;
	}
	Socket->SetNonBlocking(true);
	Socket->SetNoDelay(true);
	Socket->Connect(*Target);
	if (!Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(5.0)) || Socket->GetConnectionState() != SCS_Connected)
	{
		OutError = FString::Printf(TEXT("could not connect to %s:%d"), *Host, Port);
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
	for (;;)
	{
		const int32 Result = SSL_do_handshake(Ssl);
		if (!FlushOut(Deadline))
		{
			break;
		}
		if (Result == 1)
		{
			if (SSL_get_verify_result(Ssl) == X509_V_OK)
			{
				return true;
			}
			break;
		}
		if (SSL_get_error(Ssl, Result) != SSL_ERROR_WANT_READ || FillIn(Deadline) <= 0)
		{
			break;
		}
	}
	OutError = FString::Printf(TEXT("TLS with %s failed or its certificate did not verify"), *Host);
	Close();
	return false;
}

bool FMcpTlsClient::FlushOut(double Deadline)
{
	uint8 Buffer[16384];
	for (int32 Read = BIO_read(Out, Buffer, sizeof(Buffer)); Read > 0; Read = BIO_read(Out, Buffer, sizeof(Buffer)))
	{
		for (int32 Sent = 0; Sent < Read;)
		{
			int32 Now = 0;
			const double Left = Deadline - FPlatformTime::Seconds();
			if (Left <= 0.0 || !Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(FMath::Min(Left, 1.0))))
			{
				if (Left <= 0.0)
				{
					return false;
				}
				continue;
			}
			if (!Socket->Send(Buffer + Sent, Read - Sent, Now) || Now < 0)
			{
				return false;
			}
			Sent += Now;
		}
	}
	return true;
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
		if (!Socket->Recv(Buffer, sizeof(Buffer), Read) || Read <= 0)
		{
			return -1;
		}
		return BIO_write(In, Buffer, Read) == Read ? Read : -1;
	} while (FPlatformTime::Seconds() < Deadline);
	return 0;
}

bool FMcpTlsClient::Write(const void* Data, int32 Size, double TimeoutSeconds)
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	const uint8* Bytes = static_cast<const uint8*>(Data);
	for (int32 Done = 0; Ssl && Done < Size;)
	{
		const int32 Result = SSL_write(Ssl, Bytes + Done, Size - Done);
		if (!FlushOut(Deadline))
		{
			return false;
		}
		if (Result > 0)
		{
			Done += Result;
		}
		else if (SSL_get_error(Ssl, Result) != SSL_ERROR_WANT_READ || FillIn(Deadline) <= 0)
		{
			return false;
		}
	}
	return Ssl != nullptr;
}

int32 FMcpTlsClient::Read(uint8* Buffer, int32 Size, double WaitSeconds)
{
	const double Deadline = FPlatformTime::Seconds() + WaitSeconds;
	while (Ssl)
	{
		const int32 Result = SSL_read(Ssl, Buffer, Size);
		if (!FlushOut(Deadline + 5.0))
		{
			return -1;
		}
		if (Result > 0)
		{
			return Result;
		}
		if (SSL_get_error(Ssl, Result) != SSL_ERROR_WANT_READ)
		{
			return -1;
		}
		const int32 Filled = FillIn(Deadline);
		if (Filled <= 0)
		{
			return Filled;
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
bool FMcpTlsClient::FlushOut(double) { return false; }
int32 FMcpTlsClient::FillIn(double) { return -1; }
#endif
