#pragma once

#include "CoreMinimal.h"

// The bridge speaks TLS where the engine hands an OS socket over (5.7 and later) and has OpenSSL.
#if WITH_DEV_AUTOMATION_TESTS && WITH_SSL && MCP_HAS_SOCKET_RELEASE_NATIVE
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Tests/Transport/McpBridgeSocketTestPair.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"
#include "Transport/WebSocket/McpBridgeWebSocketOpenSsl.h"

// A bridge connection over TLS on loopback for the socket tests, with a TLS peer of the test's own.
namespace McpBridgeSocketTls
{
using namespace McpBridgeSocketTest;

// A self-signed P-256 certificate and its key, as PEM files.
inline bool WriteCertificate(const FString& CertPath, const FString& KeyPath)
{
	EVP_PKEY* Key = nullptr;
	EVP_PKEY_CTX* KeyContext = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
	const bool bKey = KeyContext && EVP_PKEY_keygen_init(KeyContext) == 1 &&
		EVP_PKEY_CTX_set_ec_paramgen_curve_nid(KeyContext, NID_X9_62_prime256v1) == 1 && EVP_PKEY_keygen(KeyContext, &Key) == 1;
	EVP_PKEY_CTX_free(KeyContext);
	X509* Cert = bKey ? X509_new() : nullptr;
	bool bSigned = false;
	if (Cert)
	{
		ASN1_INTEGER_set(X509_get_serialNumber(Cert), 1);
		X509_gmtime_adj(X509_getm_notBefore(Cert), -60);
		X509_gmtime_adj(X509_getm_notAfter(Cert), 24 * 3600);
		X509_set_pubkey(Cert, Key);
		X509_NAME* Name = X509_get_subject_name(Cert);
		X509_NAME_add_entry_by_txt(Name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("127.0.0.1"), -1, -1, 0);
		X509_set_issuer_name(Cert, Name);
		bSigned = X509_sign(Cert, Key, EVP_sha256()) > 0;
	}
	const auto Save = [](TFunctionRef<int(BIO*)> Write, const FString& Path) {
		BIO* Memory = BIO_new(BIO_s_mem());
		char* Data = nullptr;
		const long Length = Memory && Write(Memory) == 1 ? BIO_get_mem_data(Memory, &Data) : 0;
		const bool bSaved = Length > 0 && FFileHelper::SaveArrayToFile(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Data), static_cast<int32>(Length)), *Path);
		BIO_free(Memory);
		return bSaved;
	};
	const bool bSaved = bSigned && Save([Cert](BIO* Out) { return PEM_write_bio_X509(Out, Cert); }, CertPath) &&
		Save([Key](BIO* Out) { return PEM_write_bio_PrivateKey(Out, Key, nullptr, nullptr, 0, nullptr, nullptr); }, KeyPath);
	X509_free(Cert);
	EVP_PKEY_free(Key);
	return bSaved;
}

// A masked client frame of Length (at most 125) bytes.
inline TArray<uint8> MaskedFrame(const uint8 OpCode, const int32 Length)
{
	TArray<uint8> Frame = {static_cast<uint8>(0x80 | OpCode), static_cast<uint8>(0x80 | Length), 1, 2, 3, 4};
	for (int32 Index = 0; Index < Length; ++Index)
	{
		Frame.Add(static_cast<uint8>('p' ^ (Index % 4 + 1)));
	}
	return Frame;
}

// The test's TLS client, on a non-blocking socket: one thread at a time drives it, and no call waits on the bridge.
struct FPeer
{
	SSL_CTX* Context = nullptr;
	SSL* Ssl = nullptr;
	UPTRINT Socket = 0;
	TArray<uint8> Received;

	~FPeer()
	{
		Close();
		SSL_free(Ssl);
		SSL_CTX_free(Context);
	}

	void Close()
	{
		if (Socket != 0)
		{
			BIO_closesocket(static_cast<int>(Socket));
			Socket = 0;
		}
	}

	// One SSL call, asked again while OpenSSL wants the socket, for at most Seconds: its result, or -1.
	int32 Retry(TFunctionRef<int()> Call, const double Seconds)
	{
		const double Deadline = FPlatformTime::Seconds() + Seconds;
		for (;;)
		{
			ERR_clear_error();
			const int Result = Call();
			const int Error = Result > 0 ? SSL_ERROR_NONE : SSL_get_error(Ssl, Result);
			if (Result > 0 || (Error != SSL_ERROR_WANT_READ && Error != SSL_ERROR_WANT_WRITE) || FPlatformTime::Seconds() > Deadline)
			{
				return Result > 0 ? Result : -1;
			}
			FPlatformProcess::Sleep(0.001f);
		}
	}

	// One read of what has arrived; false once the connection has ended.
	bool ReadSome()
	{
		uint8 Buffer[16384];
		ERR_clear_error();
		const int Result = SSL_read(Ssl, Buffer, sizeof(Buffer));
		if (Result > 0)
		{
			Received.Append(Buffer, Result);
			return true;
		}
		const int Error = SSL_get_error(Ssl, Result);
		return Error == SSL_ERROR_WANT_READ || Error == SSL_ERROR_WANT_WRITE;
	}

	// Reads, and drops, what arrives until the connection ends: true when it ends within Seconds.
	bool EndsWithin(const double Seconds)
	{
		const double Deadline = FPlatformTime::Seconds() + Seconds;
		while (FPlatformTime::Seconds() < Deadline)
		{
			const bool bOpen = ReadSome();
			const bool bRead = Received.Num() > 0;
			Received.Reset();
			if (!bOpen)
			{
				return true;
			}
			if (!bRead)
			{
				FPlatformProcess::Sleep(0.001f);
			}
		}
		return false;
	}

	// TLS over the pair's client end, then the WebSocket upgrade, its 101 response read.
	bool Open(FSocket*& Client)
	{
		Socket = Client->ReleaseNativeSocket();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Client);
		Client = nullptr;
		Context = SSL_CTX_new(TLS_client_method());
		Ssl = Context ? SSL_new(Context) : nullptr;
		if (!Ssl || Socket == 0 || BIO_socket_nbio(static_cast<int>(Socket), 1) != 1 || SSL_set_fd(Ssl, static_cast<int>(Socket)) != 1)
		{
			return false;
		}
		const TArray<uint8> Upgrade = UpgradeRequest();
		if (Retry([this] { return SSL_connect(Ssl); }, 10.0) != 1 ||
			Retry([this, &Upgrade] { return SSL_write(Ssl, Upgrade.GetData(), Upgrade.Num()); }, 10.0) != Upgrade.Num())
		{
			return false;
		}
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (FPlatformTime::Seconds() < Deadline && ReadSome())
		{
			for (int32 End = 0; End + 4 <= Received.Num(); ++End)
			{
				if (FMemory::Memcmp(Received.GetData() + End, "\r\n\r\n", 4) == 0)
				{
					const bool bSwitched = End >= 12 && FMemory::Memcmp(Received.GetData(), "HTTP/1.1 101", 12) == 0;
					Received.RemoveAt(0, End + 4);
					return bSwitched;
				}
			}
			FPlatformProcess::Sleep(0.001f);
		}
		return false;
	}

	// The next whole frame read (a server frame is never masked): its opcode and payload, taken out of Received.
	bool NextFrame(uint8& OpCode, TArray<uint8>& Payload)
	{
		int32 At = 2;
		uint64 Length = Received.Num() >= 2 ? Received[1] & 0x7F : 0;
		const int32 Extra = Length == 126 ? 2 : Length == 127 ? 8 : 0;
		if (Received.Num() < 2 + Extra)
		{
			return false;
		}
		for (Length = Extra ? 0 : Length; At < 2 + Extra; ++At)
		{
			Length = (Length << 8) | Received[At];
		}
		if (static_cast<uint64>(Received.Num() - At) < Length)
		{
			return false;
		}
		OpCode = Received[0] & 0x0F;
		Payload = TArray<uint8>(Received.GetData() + At, static_cast<int32>(Length));
		Received.RemoveAt(0, At + static_cast<int32>(Length));
		return true;
	}
};

// A TLS bridge connection to an FPeer, upgraded, with a certificate of its own under Saved; all of it gone after.
struct FTlsConnection
{
	FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWireTlsTest"), FGuid::NewGuid().ToString());
	FPair Pair;
	TSharedPtr<FMcpBridgeWebSocket> Connection;
	FPeer Peer;
	bool bConnected = false;
	int32 Closed = 0;

	bool Open(FAutomationTestBase& Test)
	{
		const FString Cert = Folder / TEXT("cert.pem");
		const FString Key = Folder / TEXT("key.pem");
		Pair = OpenPair();
		if (!Test.TestTrue(TEXT("a certificate is written and a loopback connection opens"), WriteCertificate(Cert, Key) && Pair.Accepted))
		{
			return false;
		}
		Connection = MakeShared<FMcpBridgeWebSocket>(Pair.Accepted, true, Cert, Key);
		Pair.Accepted = nullptr;
		Connection->ConnectedDelegate.AddLambda([this](TSharedPtr<FMcpBridgeWebSocket>) { bConnected = true; });
		Connection->ClosedDelegate.AddLambda([this](TSharedPtr<FMcpBridgeWebSocket>, int32, const FString&, bool) { ++Closed; });
		Connection->Connect();
		const bool bPeer = Peer.Open(Pair.Client);
		PumpGameThread([this] { return bConnected; }, 5.0);
		Connection->NotifyMessageHandlerRegistered();
		return Test.TestTrue(TEXT("the peer completes TLS and the WebSocket upgrade"), bPeer && bConnected);
	}

	~FTlsConnection()
	{
		Connection.Reset();
		Peer.Close();
		Destroy(Pair.Accepted);
		Destroy(Pair.Client);
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	}
};
} // namespace McpBridgeSocketTls
#endif
