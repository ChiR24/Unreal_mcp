// McpTunnelChannelTests.cpp — one public connection through FMcpTunnelChannel, all on this machine: a TLS visitor
// (OpenSSL over memory BIOs, as the relay's bytes would arrive) and a door this test listens on itself (127.0.0.1, a
// port the system picks; never the remote door). When the relay delivers the visitor's last records and its end in
// one read, every byte reaches the door before the door hears EOF, and the door's answer and close reach the visitor.

#include "MCP/RemoteAccess/Tunnel/McpTunnelChannel.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_SSL
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#define UI OSSL_UI
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#undef UI
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
// A throwaway P-256 key and self-signed certificate (the visitor here does not verify it).
SSL_CTX* TunnelTestServerContext()
{
	EVP_PKEY* Key = nullptr;
	EVP_PKEY_CTX* KeyContext = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
	const bool bKey = KeyContext && EVP_PKEY_keygen_init(KeyContext) == 1
		&& EVP_PKEY_CTX_set_ec_paramgen_curve_nid(KeyContext, NID_X9_62_prime256v1) == 1 && EVP_PKEY_keygen(KeyContext, &Key) == 1;
	EVP_PKEY_CTX_free(KeyContext);
	X509* Certificate = bKey ? X509_new() : nullptr;
	X509_NAME* Name = Certificate ? X509_get_subject_name(Certificate) : nullptr;
	SSL_CTX* Context = Name ? SSL_CTX_new(TLS_server_method()) : nullptr;
	const bool bMade = Context && X509_set_version(Certificate, 2) == 1 && ASN1_INTEGER_set(X509_get_serialNumber(Certificate), 1) == 1
		&& X509_gmtime_adj(X509_getm_notBefore(Certificate), 0) != nullptr && X509_gmtime_adj(X509_getm_notAfter(Certificate), 3600) != nullptr
		&& X509_NAME_add_entry_by_txt(Name, "CN", MBSTRING_UTF8, reinterpret_cast<const unsigned char*>("visitor.test"), -1, -1, 0) == 1
		&& X509_set_issuer_name(Certificate, Name) == 1 && X509_set_pubkey(Certificate, Key) == 1 && X509_sign(Certificate, Key, EVP_sha256()) > 0
		&& SSL_CTX_use_certificate(Context, Certificate) == 1 && SSL_CTX_use_PrivateKey(Context, Key) == 1;
	X509_free(Certificate);
	EVP_PKEY_free(Key);
	if (!bMade)
	{
		SSL_CTX_free(Context);
		return nullptr;
	}
	return Context;
}

void TunnelTestTake(BIO* From, TArray<uint8>& To)
{
	uint8 Buffer[16384];
	for (int32 Read = BIO_read(From, Buffer, sizeof(Buffer)); Read > 0; Read = BIO_read(From, Buffer, sizeof(Buffer)))
	{
		To.Append(Buffer, Read);
	}
}

// What the channel has for the visitor, written into the visitor's TLS.
void TunnelTestToVisitor(FMcpTunnelChannel& Channel, BIO* VisitorIn)
{
	TArray<uint8> Bytes;
	Channel.TakeForVisitor(Bytes);
	if (Bytes.Num() > 0)
	{
		BIO_write(VisitorIn, Bytes.GetData(), Bytes.Num());
	}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTunnelChannelDrainTest,
	"EngineWire.RemoteAccess.TunnelChannel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTunnelChannelDrainTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	SSL_CTX* ServerContext = TunnelTestServerContext();
	SSL_CTX* VisitorContext = SSL_CTX_new(TLS_client_method());
	if (!TestNotNull(TEXT("a socket subsystem"), Sockets) || !TestNotNull(TEXT("a server context"), ServerContext)
		|| !TestNotNull(TEXT("a visitor context"), VisitorContext))
	{
		SSL_CTX_free(ServerContext);
		SSL_CTX_free(VisitorContext);
		return false;
	}
	SSL_CTX_set_verify(VisitorContext, SSL_VERIFY_NONE, nullptr);
	SSL* Visitor = SSL_new(VisitorContext);
	BIO* VisitorIn = BIO_new(BIO_s_mem());
	BIO* VisitorOut = BIO_new(BIO_s_mem());
	BIO_set_mem_eof_return(VisitorIn, -1);
	SSL_set_bio(Visitor, VisitorIn, VisitorOut);
	SSL_set_connect_state(Visitor);

	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
	bool bValidIp = false;
	Address->SetIp(TEXT("127.0.0.1"), bValidIp);
	Address->SetPort(0);
	FSocket* Listener = Sockets->CreateSocket(NAME_Stream, TEXT("McpTunnelTestDoor"), Address->GetProtocolType());
	const bool bListening = Listener && Listener->Bind(*Address) && Listener->Listen(4);
	TestTrue(TEXT("the test door listens on loopback"), bValidIp && bListening);

	FMcpTunnelChannel Channel(7, bListening ? Listener->GetPortNo() : 0);
	TestTrue(TEXT("the channel starts"), Channel.Start(ServerContext));
	bool bVisitorReady = false;
	bool bDoorReached = false;
	TArray<uint8> Bytes;
	for (int32 Round = 0; bListening && Round < 50 && !(bVisitorReady && bDoorReached); ++Round)
	{
		bVisitorReady = bVisitorReady || SSL_do_handshake(Visitor) == 1;
		Bytes.Reset();
		TunnelTestTake(VisitorOut, Bytes);
		Channel.FromVisitor(Bytes);
		Channel.Step(FPlatformTime::Seconds());
		TunnelTestToVisitor(Channel, VisitorIn);
		Listener->HasPendingConnection(bDoorReached);
	}
	TestTrue(TEXT("the visitor completes TLS and the channel reaches the door"), bVisitorReady && bDoorReached);
	FSocket* Door = bDoorReached ? Listener->Accept(TEXT("McpTunnelTestDoorSide")) : nullptr;

	// The relay's last data frames and its end arrive in one read: both are handed over before the channel steps.
	TArray<uint8> Request;
	for (int32 Index = 0; Index < 40000; ++Index)
	{
		Request.Add(static_cast<uint8>('a' + Index % 26));
	}
	TestEqual(TEXT("the visitor writes its request"), SSL_write(Visitor, Request.GetData(), Request.Num()), Request.Num());
	Bytes.Reset();
	TunnelTestTake(VisitorOut, Bytes);
	Channel.FromVisitor(Bytes);
	Channel.VisitorEnded();
	TArray<uint8> AtDoor;
	bool bDoorEof = false;
	uint8 Buffer[16384];
	for (const double Deadline = FPlatformTime::Seconds() + 5.0; Door && !bDoorEof && FPlatformTime::Seconds() < Deadline;)
	{
		Channel.Step(FPlatformTime::Seconds());
		int32 Read = 0;
		if (Door->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(20.0)))
		{
			bDoorEof = !Door->Recv(Buffer, sizeof(Buffer), Read);
			AtDoor.Append(Buffer, Read);
		}
	}
	TestTrue(TEXT("the door hears the end of the request"), bDoorEof);
	TestEqual(TEXT("every byte of the request reaches the door first"), AtDoor.Num(), Request.Num());
	TestTrue(TEXT("unchanged"), AtDoor == Request);
	TestTrue(TEXT("and the channel is not reset"), Channel.ResetCode.IsEmpty());

	// The door answers and closes: the answer reaches the visitor, then TLS's close.
	const char Answer[] = "HTTP/1.1 204 No Content\r\n\r\n";
	int32 Sent = 0;
	TestTrue(TEXT("the door answers"), Door && Door->Send(reinterpret_cast<const uint8*>(Answer), sizeof(Answer) - 1, Sent));
	if (Door)
	{
		Door->Close();
		Sockets->DestroySocket(Door);
	}
	for (const double Deadline = FPlatformTime::Seconds() + 5.0; !Channel.bEnded && Channel.ResetCode.IsEmpty() && FPlatformTime::Seconds() < Deadline;)
	{
		Channel.Step(FPlatformTime::Seconds());
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("the door's close ends the channel"), Channel.bEnded && Channel.ResetCode.IsEmpty());
	TunnelTestToVisitor(Channel, VisitorIn);
	TArray<uint8> AtVisitor;
	for (int32 Read = SSL_read(Visitor, Buffer, sizeof(Buffer)); Read > 0; Read = SSL_read(Visitor, Buffer, sizeof(Buffer)))
	{
		AtVisitor.Append(Buffer, Read);
	}
	TestEqual(TEXT("the visitor reads the answer"), AtVisitor.Num(), static_cast<int32>(sizeof(Answer) - 1));
	TestTrue(TEXT("then TLS's close"), SSL_get_error(Visitor, SSL_read(Visitor, Buffer, sizeof(Buffer))) == SSL_ERROR_ZERO_RETURN);

	SSL_free(Visitor);
	SSL_CTX_free(VisitorContext);
	SSL_CTX_free(ServerContext);
	if (Listener)
	{
		Listener->Close();
		Sockets->DestroySocket(Listener);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_SSL
