// McpTunnelFilesTests.cpp — the built-in tunnel's saved identity: tunnel.json and certificate.json round-trip through
// the JSON writer whatever the server's id holds, only an id fit for an API path counts as allocated, the secrets are
// created readable by this account only, and the certificate with its chain is one file that a save brings up to date
// (also from the layout saved before, with certificate.pem and chain.pem). Every file goes to a directory of its own
// under Saved/Automation/Transient, never to Saved/MCP.

#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_LINUX || PLATFORM_MAC
#include <sys/stat.h>
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTunnelFilesTest,
	"EngineWire.RemoteAccess.TunnelFiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTunnelFilesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpTunnelIdentity Identity;
	Identity.Id = TEXT("ab\"c\\d");
	Identity.Hostname = TEXT("abc123.tunnel.example.test");
	FMcpTunnelIdentity Read;
	TestTrue(TEXT("tunnel.json reads back"), McpTunnelStore::ReadMetadata(McpTunnelStore::MetadataJson(Identity), Read));
	TestEqual(TEXT("an id holding a quote and a backslash survives the round trip"), Read.Id, Identity.Id);
	TestEqual(TEXT("and so does the hostname"), Read.Hostname, Identity.Hostname);
	TestFalse(TEXT("text that is not JSON is not tunnel.json"), McpTunnelStore::ReadMetadata(TEXT("{\"id\":\"a\"b\"}"), Read));

	const TCHAR* const Ids[] = { TEXT("abc123"), TEXT("A-b_9"), TEXT("x") };
	for (const TCHAR* Id : Ids)
	{
		TestTrue(*FString::Printf(TEXT("'%s' is a tunnel id"), Id), McpTunnelIdentity::IsTunnelId(Id));
	}
	const TCHAR* const NotIds[] = { TEXT(""), TEXT("ab\"c"), TEXT("a/b"), TEXT(".."), TEXT("a?b"), TEXT("a b"), TEXT("a%2f"),
		TEXT("café"), TEXT("0123456789012345678901234567890123456789012345678901234567890123") };
	for (const TCHAR* Id : NotIds)
	{
		TestFalse(*FString::Printf(TEXT("'%s' is not a tunnel id"), Id), McpTunnelIdentity::IsTunnelId(Id));
	}
	Identity.Token = TEXT("token-value");
	TestFalse(TEXT("an id unfit for an API path is not an allocated tunnel"), McpTunnelIdentity::IsAllocated(Identity));
	Identity.Id = TEXT("abc123");
	TestTrue(TEXT("an id, a hostname and a token are"), McpTunnelIdentity::IsAllocated(Identity));
	Identity.Hostname = TEXT("Not A Host");
	TestFalse(TEXT("not with a hostname that is not one"), McpTunnelIdentity::IsAllocated(Identity));
	Identity.Hostname = TEXT("abc123.tunnel.example.test");

	Identity.CertificatePem = TEXT("-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n");
	Identity.ChainPem = TEXT("-----BEGIN CERTIFICATE-----\nBBBB\n-----END CERTIFICATE-----\n");
	TestTrue(TEXT("certificate.json reads back"), McpTunnelStore::ReadCertificate(McpTunnelStore::CertificateJson(Identity), Read));
	TestEqual(TEXT("with the certificate as it was"), Read.CertificatePem, Identity.CertificatePem);
	TestEqual(TEXT("and its chain"), Read.ChainPem, Identity.ChainPem);
	TestFalse(TEXT("a file without a certificate is no certificate"), McpTunnelStore::ReadCertificate(TEXT("{\"chain\":\"x\"}"), Read));

	IFileManager& Files = IFileManager::Get();
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("TunnelFiles-") + FGuid::NewGuid().ToString());
	Identity.PrivateKeyPem = TEXT("-----BEGIN PRIVATE KEY-----\nKKKK\n-----END PRIVATE KEY-----\n");
	Identity.CsrPem = TEXT("-----BEGIN CERTIFICATE REQUEST-----\nRRRR\n-----END CERTIFICATE REQUEST-----\n");
	TestTrue(TEXT("a pending identity is saved"), McpTunnelStore::SavePending(Directory, Identity));
	TestTrue(TEXT("with a route"), McpTunnelStore::EnsureRoute(Directory, Identity) && Identity.Route.Len() == 26);
	Read = McpTunnelStore::Load(Directory);
	TestTrue(TEXT("and loads as the same tunnel"), Read.Id == Identity.Id && Read.Hostname == Identity.Hostname
		&& Read.Token == Identity.Token && Read.PrivateKeyPem == Identity.PrivateKeyPem && Read.CsrPem == Identity.CsrPem);
	TestFalse(TEXT("without a certificate yet"), Read.HasCertificate());
#if PLATFORM_LINUX || PLATFORM_MAC
	const TCHAR* const Secrets[] = { TEXT("token"), TEXT("private-key.pem"), TEXT("route") };
	for (const TCHAR* Secret : Secrets)
	{
		struct stat Info = {};
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(Directory, Secret));
		TestTrue(*FString::Printf(TEXT("%s is readable by this account only"), Secret),
			stat(TCHAR_TO_UTF8(*Path), &Info) == 0 && (Info.st_mode & 0777) == (S_IRUSR | S_IWUSR));
	}
#endif
	TestFalse(TEXT("no temporary file is left"), Files.FileExists(*FPaths::Combine(Directory, TEXT("token.tmp"))));

	// The layout saved before: the certificate and its chain in files of their own.
	FFileHelper::SaveStringToFile(TEXT("old leaf"), *FPaths::Combine(Directory, TEXT("certificate.pem")));
	FFileHelper::SaveStringToFile(TEXT("old chain"), *FPaths::Combine(Directory, TEXT("chain.pem")));
	Read = McpTunnelStore::Load(Directory);
	TestTrue(TEXT("the earlier layout still loads"), Read.CertificatePem == TEXT("old leaf") && Read.ChainPem == TEXT("old chain"));
	TestTrue(TEXT("a certificate is saved"), McpTunnelStore::SaveCertificate(Directory, Identity));
	TestFalse(TEXT("into one file, the earlier ones gone"), Files.FileExists(*FPaths::Combine(Directory, TEXT("certificate.pem")))
		|| Files.FileExists(*FPaths::Combine(Directory, TEXT("chain.pem"))));
	Read = McpTunnelStore::Load(Directory);
	TestTrue(TEXT("and loads with its chain"), Read.CertificatePem == Identity.CertificatePem && Read.ChainPem == Identity.ChainPem);

	// A saved copy that differs from the certificate in use is written again, though the certificate did not change.
	const FString CertificateFile = FPaths::Combine(Directory, TEXT("certificate.json"));
	FFileHelper::SaveStringToFile(TEXT("{\"certificate\":\"half"), *CertificateFile);
	TestTrue(TEXT("a damaged copy is saved again"), McpTunnelStore::SaveCertificate(Directory, Identity));
	Read = McpTunnelStore::Load(Directory);
	TestTrue(TEXT("whole"), Read.CertificatePem == Identity.CertificatePem && Read.ChainPem == Identity.ChainPem);
	const FDateTime LongAgo(2001, 1, 1);
	Files.SetTimeStamp(*CertificateFile, LongAgo);
	TestTrue(TEXT("the same certificate is not written again"), McpTunnelStore::SaveCertificate(Directory, Identity)
		&& Files.GetTimeStamp(*CertificateFile) == LongAgo);

	TestTrue(TEXT("a new tunnel saved over the directory"), McpTunnelStore::SavePending(Directory, Identity));
	TestFalse(TEXT("does not keep the earlier tunnel's certificate"), McpTunnelStore::Load(Directory).HasCertificate());

	Files.DeleteDirectory(*Directory, false, true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
