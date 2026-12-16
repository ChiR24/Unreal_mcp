// McpRemoteAddressTests.cpp — the address rules remote access stands on: a public address is https (http only for a
// loopback host) with no path; the remote door answers only a Host header naming that address, so a request a DNS
// rebinding page or another tunnel sends there is refused; a loopback Host is recognized only as loopback; and an MCP
// path is /mcp or /connect/<code>.

#include "MCP/RemoteAccess/McpRemoteConfig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteAddressTest,
	"EngineWire.RemoteAccess.Address",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteAddressTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString Origin;
	FString Authority;
	FString Error;
	TestTrue(TEXT("an https address is taken"), McpRemoteConfig::ParsePublicUrl(TEXT("https://Editor.Example.test/"), Origin, Authority, Error));
	TestEqual(TEXT("as its origin, host lower-case"), Origin, FString(TEXT("https://editor.example.test")));
	TestEqual(TEXT("and its authority"), Authority, FString(TEXT("editor.example.test")));
	TestTrue(TEXT("the default port is left out"), McpRemoteConfig::ParsePublicUrl(TEXT("https://editor.example.test:443"), Origin, Authority, Error)
		&& Authority == TEXT("editor.example.test"));
	TestTrue(TEXT("another port is kept"), McpRemoteConfig::ParsePublicUrl(TEXT("https://editor.example.test:8443"), Origin, Authority, Error)
		&& Authority == TEXT("editor.example.test:8443"));
	TestTrue(TEXT("http is taken for a loopback host"), McpRemoteConfig::ParsePublicUrl(TEXT("http://127.0.0.1:3001"), Origin, Authority, Error));
	const TCHAR* const Refused[] = {
		TEXT("http://editor.example.test"), TEXT("https://editor.example.test/mcp"), TEXT("https://editor.example.test/?x=1"),
		TEXT("https://user@editor.example.test"), TEXT("https://editor.example.test:99999"), TEXT("ftp://editor.example.test"),
		TEXT("editor.example.test"), TEXT("https://edi_tor.example.test"), TEXT("https://-editor.example.test") };
	for (const TCHAR* Url : Refused)
	{
		TestFalse(*FString::Printf(TEXT("'%s' is not a public address"), Url), McpRemoteConfig::ParsePublicUrl(Url, Origin, Authority, Error));
	}

	FMcpRemoteConfig Config;
	Config.bEnabled = true;
	Config.Origin = TEXT("https://abc123.example.test");
	Config.Authority = TEXT("abc123.example.test");
	TestTrue(TEXT("the door answers its own host"), McpRemoteConfig::HostMatches(TEXT("abc123.example.test"), Config));
	TestTrue(TEXT("in any case"), McpRemoteConfig::HostMatches(TEXT("ABC123.Example.Test"), Config));
	TestTrue(TEXT("with the default port named"), McpRemoteConfig::HostMatches(TEXT("abc123.example.test:443"), Config));
	const TCHAR* const OtherHosts[] = {
		TEXT("abc123.example.test:8443"), TEXT("evil.example.test"), TEXT("abc123.example.test.evil.test"),
		TEXT("127.0.0.1:3001"), TEXT("localhost"), TEXT("") };
	for (const TCHAR* Host : OtherHosts)
	{
		TestFalse(*FString::Printf(TEXT("the door refuses Host '%s'"), Host), McpRemoteConfig::HostMatches(Host, Config));
	}
	Config.bEnabled = false;
	TestFalse(TEXT("a door that is off answers no host"), McpRemoteConfig::HostMatches(TEXT("abc123.example.test"), Config));

	// A loopback host, alone, with a port, or with the empty port RFC 3986 allows, in any letter case.
	const TCHAR* const Loopback[] = { TEXT("localhost"), TEXT("localhost:3000"), TEXT("127.0.0.1:3000"), TEXT("127.1.2.3"), TEXT("[::1]:3000"),
		TEXT("LOCALHOST:3000"), TEXT("  localhost:3000  "), TEXT("localhost:"), TEXT("127.0.0.1"), TEXT("127.1"), TEXT("127.255.255.255:65535"),
		TEXT("[::1]"), TEXT("[::1]:"), TEXT("::1"), TEXT("localhost:1") };
	for (const TCHAR* Host : Loopback)
	{
		TestTrue(*FString::Printf(TEXT("'%s' is loopback"), Host), McpRemoteConfig::IsLoopbackHost(Host));
	}
	// Another machine's name that only starts or ends like loopback; a loopback host followed by what is no port; and
	// spellings of loopback no client sends in a Host header, refused rather than guessed at.
	const TCHAR* const NotLoopback[] = {
		TEXT("localhost.evil.test"), TEXT("127.0.0.1.evil.test"), TEXT("abc123.example.test"), TEXT("10.0.0.1"), TEXT("[::2]"),
		TEXT("evil.test:3000"), TEXT("localhost.evil.test:3000"), TEXT("evil-localhost"), TEXT("notlocalhost"), TEXT("127.evil.test"),
		TEXT("1127.0.0.1"), TEXT("128.0.0.1"), TEXT("127.0.0.1.nip.io"), TEXT("0.0.0.0"), TEXT("192.168.1.10:3000"),
		TEXT("localhost:evil"), TEXT("localhost:evil.test"), TEXT("localhost:3000@evil.test"), TEXT("localhost:3000:evil.test"),
		TEXT("localhost:0"), TEXT("localhost:65536"), TEXT("localhost:-1"), TEXT("localhost:30 00"), TEXT("localhost: 3000"),
		TEXT("127.0.0.1:evil"), TEXT("[::1]evil.test"), TEXT("[::1].evil.test:3000"), TEXT("[::1]3000"), TEXT("[::1]:evil"),
		TEXT("[::1"), TEXT("::1]"), TEXT("::1:3000"), TEXT("[::ffff:127.0.0.1]"), TEXT("[0:0:0:0:0:0:0:1]"), TEXT("[::1%25lo0]"),
		TEXT("localhost."), TEXT("localhost.localdomain"), TEXT("foo.localhost"), TEXT("2130706433"), TEXT("0x7f.0.0.1"),
		TEXT("017700000001"), TEXT("127.0.0.1, evil.test"), TEXT("evil.test, localhost"), TEXT("localhost evil.test"), TEXT(":3000"),
		TEXT("["), TEXT("]"), TEXT("[]"), TEXT(":"), TEXT("@localhost"), TEXT("user@localhost"), TEXT("http://localhost"), TEXT("localhost/"),
		TEXT("127.0.0.1.1.1.1.1.1"), TEXT("127.0.0.1x"), TEXT(""), TEXT("   ") };
	for (const TCHAR* Host : NotLoopback)
	{
		TestFalse(*FString::Printf(TEXT("'%s' is not loopback"), Host), McpRemoteConfig::IsLoopbackHost(Host));
	}

	TestTrue(TEXT("/mcp is the MCP path"), McpRemoteConfig::IsMcpPath(TEXT("/mcp")));
	TestTrue(TEXT("and so is a connect link's"), McpRemoteConfig::IsMcpPath(TEXT("/connect/GCH-tc5H_s2u6fKtNc7YxlULyZwKo1JK")));
	const TCHAR* const NotMcp[] = {
		TEXT("/mcp/"), TEXT("/MCP"), TEXT("/connect/short"), TEXT("/connect/has.dot.in.it.0123456789"), TEXT("/connect/../mcp"),
		TEXT("/oauth/token"), TEXT("") };
	for (const TCHAR* Path : NotMcp)
	{
		TestFalse(*FString::Printf(TEXT("'%s' is not an MCP path"), Path), McpRemoteConfig::IsMcpPath(Path));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
