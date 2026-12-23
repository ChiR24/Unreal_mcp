// McpTunnelCertificateTests.cpp — the built-in tunnel's certificate rules, on keys and certificates made here: the
// expiry is read from the certificate itself, a chain with a certificate that does not parse makes no TLS context (an
// empty chain and a whole one do), a certificate the server reports ready replaces the one in use only when it
// differs, has not expired and loads with the key, and a running tunnel whose certificate expires says it failed and
// withdraws its address.

#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_SSL
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#define UI OSSL_UI
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#undef UI
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
// A self-signed certificate for KeyPem's key, valid from FromSeconds to ToSeconds around now; empty on failure.
FString TunnelTestCertificate(const FString& KeyPem, const char* CommonName, long Serial, long FromSeconds, long ToSeconds)
{
	const FTCHARToUTF8 KeyText(*KeyPem);
	BIO* KeyBio = BIO_new_mem_buf(KeyText.Get(), KeyText.Length());
	EVP_PKEY* Key = KeyBio ? PEM_read_bio_PrivateKey(KeyBio, nullptr, nullptr, nullptr) : nullptr;
	X509* Certificate = Key ? X509_new() : nullptr;
	X509_NAME* Name = Certificate ? X509_get_subject_name(Certificate) : nullptr;
	const bool bMade = Name && X509_set_version(Certificate, 2) == 1 && ASN1_INTEGER_set(X509_get_serialNumber(Certificate), Serial) == 1
		&& X509_gmtime_adj(X509_getm_notBefore(Certificate), FromSeconds) && X509_gmtime_adj(X509_getm_notAfter(Certificate), ToSeconds)
		&& X509_NAME_add_entry_by_txt(Name, "CN", MBSTRING_UTF8, reinterpret_cast<const unsigned char*>(CommonName), -1, -1, 0) == 1
		&& X509_set_issuer_name(Certificate, Name) == 1 && X509_set_pubkey(Certificate, Key) == 1
		&& X509_sign(Certificate, Key, EVP_sha256()) > 0;
	BIO* PemBio = bMade ? BIO_new(BIO_s_mem()) : nullptr;
	FString Pem;
	if (PemBio && PEM_write_bio_X509(PemBio, Certificate) == 1)
	{
		char* Data = nullptr;
		const long Length = BIO_get_mem_data(PemBio, &Data);
		const FUTF8ToTCHAR Text(Data, static_cast<int32>(FMath::Max(Length, 0L)));
		Pem = FString(Text.Length(), Text.Get());
	}
	BIO_free(PemBio);
	X509_free(Certificate);
	EVP_PKEY_free(Key);
	BIO_free(KeyBio);
	ERR_clear_error();
	return Pem;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTunnelCertificateTest,
	"EngineWire.RemoteAccess.TunnelCertificates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTunnelCertificateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr long Day = 86400;
	FMcpTunnelIdentity Current;
	FString OtherKeyPem;
	FString Csr;
	if (!TestTrue(TEXT("keys are made"), McpTunnelKeys::MakeKeyAndCsr(TEXT("abc123.tunnel.example.test"), Current.PrivateKeyPem, Csr)
		&& McpTunnelKeys::MakeKeyAndCsr(TEXT("abc123.tunnel.example.test"), OtherKeyPem, Csr)))
	{
		return false;
	}
	const FDateTime Now = FDateTime::UtcNow();
	Current.CertificatePem = TunnelTestCertificate(Current.PrivateKeyPem, "abc123.tunnel.example.test", 1, -Day, 10 * Day);
	const FString Intermediate = TunnelTestCertificate(OtherKeyPem, "Tunnel Test Intermediate", 2, -Day, 400 * Day);
	const FString Renewed = TunnelTestCertificate(Current.PrivateKeyPem, "abc123.tunnel.example.test", 3, -Day, 20 * Day);
	const FString Expired = TunnelTestCertificate(Current.PrivateKeyPem, "abc123.tunnel.example.test", 4, -3 * Day, -Day);
	const FString OtherKeys = TunnelTestCertificate(OtherKeyPem, "abc123.tunnel.example.test", 5, -Day, 20 * Day);
	if (!TestTrue(TEXT("certificates are made"), !Current.CertificatePem.IsEmpty() && !Intermediate.IsEmpty() && !Renewed.IsEmpty()
		&& !Expired.IsEmpty() && !OtherKeys.IsEmpty()))
	{
		return false;
	}

	FDateTime Expiry;
	TestTrue(TEXT("the expiry is read from the certificate"), McpTunnelKeys::CertificateExpiry(Current.CertificatePem, Expiry));
	TestTrue(TEXT("as its notAfter"), FMath::Abs((Expiry - (Now + FTimespan::FromDays(10.0))).GetTotalSeconds()) < 60.0);
	TestTrue(TEXT("an expired certificate reads as expired"), McpTunnelKeys::CertificateExpiry(Expired, Expiry) && Expiry < Now);
	TestFalse(TEXT("text that is no certificate has no expiry"), McpTunnelKeys::CertificateExpiry(TEXT("not a certificate"), Expiry));

	const FString Malformed = TEXT("-----BEGIN CERTIFICATE-----\nMIIB!!not*base64!!\n-----END CERTIFICATE-----\n");
	const FString Truncated = Intermediate.Left(Intermediate.Len() / 2);
	struct FChainCase { const TCHAR* What; FString Chain; bool bLoads; };
	const FChainCase Chains[] = {
		{ TEXT("no chain"), FString(), true },
		{ TEXT("a whole chain"), Intermediate, true },
		{ TEXT("a whole chain and blank lines after it"), Intermediate + TEXT("\n\n"), true },
		{ TEXT("a malformed intermediate"), Malformed, false },
		{ TEXT("a whole intermediate, then a malformed one"), Intermediate + Malformed, false },
		{ TEXT("an intermediate cut short"), Truncated, false },
	};
	for (const FChainCase& Case : Chains)
	{
		FMcpTunnelIdentity Identity = Current;
		Identity.ChainPem = Case.Chain;
		FString Error;
		ssl_ctx_st* Context = McpTunnelKeys::MakeServerContext(Identity, Error);
		TestTrue(*FString::Printf(TEXT("a context is %s with %s"), Case.bLoads ? TEXT("made") : TEXT("refused"), Case.What),
			(Context != nullptr) == Case.bLoads);
		McpTunnelKeys::FreeServerContext(Context);
	}

	FMcpTunnelIdentity Candidate = Current;
	TestFalse(TEXT("the certificate in use is not taken again"), McpTunnelKeys::ShouldTake(Candidate, Current, Now));
	Candidate.ChainPem = Intermediate;
	TestTrue(TEXT("a new chain for the same certificate is taken"), McpTunnelKeys::ShouldTake(Candidate, Current, Now));
	Candidate.CertificatePem = Renewed;
	TestTrue(TEXT("a renewed certificate is taken"), McpTunnelKeys::ShouldTake(Candidate, Current, Now));
	TestFalse(TEXT("but not at a time after it expired"), McpTunnelKeys::ShouldTake(Candidate, Current, Now + FTimespan::FromDays(25.0)));
	Candidate.ChainPem = Intermediate + Malformed;
	TestFalse(TEXT("nor with a chain that does not parse"), McpTunnelKeys::ShouldTake(Candidate, Current, Now));
	Candidate.ChainPem.Reset();
	Candidate.CertificatePem = Expired;
	TestFalse(TEXT("an expired certificate is not taken"), McpTunnelKeys::ShouldTake(Candidate, Current, Now));
	Candidate.CertificatePem = OtherKeys;
	TestFalse(TEXT("nor one for another key"), McpTunnelKeys::ShouldTake(Candidate, Current, Now));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTunnelExpiryTest,
	"EngineWire.RemoteAccess.TunnelExpiry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTunnelExpiryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (FMcpTunnel::GetStatus().State != TEXT("off"))
	{
		AddInfo(TEXT("This editor runs its own tunnel, whose state this test would overwrite: checked where none runs."));
		return true;
	}
	// A tunnel saved with a certificate 40 seconds from expiry, for a tunnel server nobody answers for (a closed port
	// on this machine), so no renewal can come. Each start asks that server for a newer certificate first: seven tries
	// with up to 16 seconds of pauses, and on Windows two seconds a try, which knocks three times on a closed port.
	const FString Api = TEXT("https://127.0.0.1:9");
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("McpTunnelExpiry"), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const McpTunnelStore::FTestRootScope Elsewhere(Root);  // the project's own Saved/MCP/tunnel is left as it is
	const FString Directory = McpTunnelStore::Directory(Api);
	if (!TestTrue(TEXT("the test's tunnel is kept in its own folder"), Directory.StartsWith(Root)))
	{
		return false;
	}
	FMcpTunnelIdentity Saved;
	Saved.Id = TEXT("expirytest");
	Saved.Hostname = TEXT("tunnel-expiry.example.test");
	Saved.Token = TEXT("expiry-test-token");
	const bool bKey = McpTunnelKeys::MakeKeyAndCsr(Saved.Hostname, Saved.PrivateKeyPem, Saved.CsrPem);
	Saved.CertificatePem = bKey ? TunnelTestCertificate(Saved.PrivateKeyPem, "tunnel-expiry.example.test", 6, -86400, 40)
		: FString();
	if (!TestTrue(TEXT("the tunnel is saved"), McpTunnelKeys::CertificateExpiry(Saved.CertificatePem, Saved.CertificateExpiry)
		&& McpTunnelStore::SavePending(Directory, Saved) && McpTunnelStore::SaveCertificate(Directory, Saved)
		&& McpTunnelStore::EnsureRoute(Directory, Saved)))
	{
		return false;
	}
	FMcpTunnelStatus Valid, Expired;
	{
		FMcpTunnel Tunnel(Api, [] { return 0; });
		while (FDateTime::UtcNow() < Saved.CertificateExpiry && FMcpTunnel::GetStatus().Origin.IsEmpty())
		{
			FPlatformProcess::Sleep(0.1f);
		}
		Valid = FMcpTunnel::GetStatus();
		const double FailedBy = FPlatformTime::Seconds() + 120.0;
		while (FPlatformTime::Seconds() < FailedBy
			&& !(FMcpTunnel::GetStatus().State == TEXT("failed") && Saved.CertificateExpiry <= FDateTime::UtcNow()))
		{
			FPlatformProcess::Sleep(0.25f);
		}
		Expired = FMcpTunnel::GetStatus();
	}
	TestTrue(TEXT("a saved certificate that has not expired is served at the tunnel's address while the server is away"),
		Valid.Origin.EndsWith(TEXT(".tunnel-expiry.example.test")) && Valid.State != TEXT("failed"));
	TestEqual(TEXT("once it has expired, the tunnel says it failed"), Expired.State, FString(TEXT("failed")));
	TestTrue(TEXT("and why"), Expired.Error.Contains(TEXT("certificate expired")));
	TestTrue(TEXT("and withdraws its address"), Expired.Origin.IsEmpty());
	TestEqual(TEXT("the test's tunnel leaves no state behind"), FMcpTunnel::GetStatus().State, FString(TEXT("off")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_SSL
