// McpRemoteConfigRulesTests.cpp — the rules remote access's configuration and its two doors stand on: a Host header's
// port is read as the public URL's is; Tunnel Server is https only; a loopback public address does not turn away direct
// clients on this machine; a connect link's path is one rule, in any letter case, for routing and for the request log;
// and native MCP's port is MCP_NATIVE_PORT before Native MCP Port. Pure: no settings, store, door or tunnel is touched.

#include "MCP/RemoteAccess/McpRemoteConfig.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Subsystem/McpNativePort.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTLS.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"

namespace McpRemoteConfigRulesTest
{
FMcpRemoteConfig Config(const TCHAR* Url)
{
	FMcpRemoteConfig Out;
	FString Error;
	Out.bEnabled = McpRemoteConfig::ParsePublicUrl(Url, Out.Origin, Out.Authority, Error);
	return Out;
}

/** The LogMcpRemoteAccess lines this thread writes while it lives. */
class FLogLines : public FOutputDevice
{
public:
	FLogLines() { GLog->AddOutputDevice(this); }
	virtual ~FLogLines() override { GLog->RemoveOutputDevice(this); }
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (V && Category == LogMcpRemoteAccess.GetCategoryName() && FPlatformTLS::GetCurrentThreadId() == ThreadId)
		{
			FScopeLock Lock(&Guard);
			Lines.Add(V);
		}
	}
	FString TakeOne()
	{
		GLog->Flush();
		FScopeLock Lock(&Guard);
		const FString Line = Lines.Num() == 1 ? Lines[0] : FString();
		Lines.Reset();
		return Line;
	}

private:
	const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
	FCriticalSection Guard;
	TArray<FString> Lines;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteHostPortTest, "EngineWire.RemoteAccess.HostPort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteHostPortTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteConfigRulesTest;
	const FMcpRemoteConfig Padded = Config(TEXT("https://Example.test:0443"));
	TestTrue(TEXT("a public URL may spell the default port with a leading zero"), Padded.bEnabled);
	TestEqual(TEXT("its authority leaves the default port out"), Padded.Authority, FString(TEXT("example.test")));
	const TCHAR* const Named[] = { TEXT("example.test"), TEXT("example.test:443"), TEXT("example.test:0443"), TEXT("EXAMPLE.test:00443"), TEXT("example.test:") };
	for (const TCHAR* Host : Named)
	{
		TestTrue(*FString::Printf(TEXT("Host '%s' names it"), Host), McpRemoteConfig::HostMatches(Host, Padded));
	}
	const TCHAR* const NotNamed[] = { TEXT("example.test:443.0"), TEXT("example.test:+443"), TEXT("example.test:4430"),
		TEXT("example.test:8443"), TEXT("example.test:44 3"), TEXT("example.test:99999999999"), TEXT("example.test:0") };
	for (const TCHAR* Host : NotNamed)
	{
		TestFalse(*FString::Printf(TEXT("Host '%s' does not"), Host), McpRemoteConfig::HostMatches(Host, Padded));
	}
	const FMcpRemoteConfig Other = Config(TEXT("https://example.test:08443/"));
	TestEqual(TEXT("another port is kept as a plain number"), Other.Authority, FString(TEXT("example.test:8443")));
	TestTrue(TEXT("and a Host header may spell it the same way"), McpRemoteConfig::HostMatches(TEXT("example.test:08443"), Other));
	TestFalse(TEXT("but not leave it out"), McpRemoteConfig::HostMatches(TEXT("example.test"), Other));
	FString Origin;
	FString Authority;
	FString Error;
	const TCHAR* const BadPorts[] = { TEXT("https://example.test:443.5"), TEXT("https://example.test:+443"), TEXT("https://example.test:4a3"),
		TEXT("https://example.test:0"), TEXT("https://example.test:65536") };
	for (const TCHAR* Url : BadPorts)
	{
		TestFalse(*FString::Printf(TEXT("'%s' has no port"), Url), McpRemoteConfig::ParsePublicUrl(Url, Origin, Authority, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteTunnelServerTest, "EngineWire.RemoteAccess.TunnelServer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteTunnelServerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString Origin;
	FString Error;
	TestTrue(TEXT("the hosted server is taken"), McpRemoteConfig::ParseTunnelServer(TEXT("https://opentunnel.xyz"), Origin, Error));
	TestTrue(TEXT("so is one of the owner's, as an origin"), McpRemoteConfig::ParseTunnelServer(TEXT("HTTPS://Tunnel.Example.test:8443/"), Origin, Error)
		&& Origin == TEXT("https://tunnel.example.test:8443"));
	const TCHAR* const Refused[] = { TEXT("http://localhost:8080"), TEXT("http://127.0.0.1"), TEXT("http://tunnel.example.test"),
		TEXT("https://tunnel.example.test/api"), TEXT("tunnel.example.test"), TEXT("") };
	for (const TCHAR* Url : Refused)
	{
		Error.Reset();
		TestFalse(*FString::Printf(TEXT("'%s' is not a tunnel server"), Url), McpRemoteConfig::ParseTunnelServer(Url, Origin, Error));
		TestFalse(TEXT("and it says why"), Error.IsEmpty());
	}
	FString Authority;
	TestTrue(TEXT("a loopback Public URL may still be http"), McpRemoteConfig::ParsePublicUrl(TEXT("http://localhost:8080"), Origin, Authority, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteLocalDoorTest, "EngineWire.RemoteAccess.LocalDoorHost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteLocalDoorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteConfigRulesTest;
	const FMcpRemoteConfig Loopback = Config(TEXT("http://localhost"));
	TestTrue(TEXT("a loopback public address is usable"), Loopback.bEnabled);
	TestFalse(TEXT("a direct client on this machine naming it is not sent to the remote door"),
		McpRemoteConfig::NamesRemoteDoor(TEXT("localhost"), false, Loopback));
	TestFalse(TEXT("nor one naming its own port"), McpRemoteConfig::NamesRemoteDoor(TEXT("localhost:3000"), false, Loopback));
	TestTrue(TEXT("a forwarded request naming it is"), McpRemoteConfig::NamesRemoteDoor(TEXT("localhost"), true, Loopback));

	const FMcpRemoteConfig Public = Config(TEXT("https://abc123.example.test"));
	TestTrue(TEXT("a request naming a public address is sent to the remote door, forwarded or not"),
		McpRemoteConfig::NamesRemoteDoor(TEXT("abc123.example.test"), false, Public)
		&& McpRemoteConfig::NamesRemoteDoor(TEXT("ABC123.example.test:443"), true, Public));
	TestFalse(TEXT("a local client is not"), McpRemoteConfig::NamesRemoteDoor(TEXT("localhost:3000"), false, Public));
	FMcpRemoteConfig Off = Public;
	Off.bEnabled = false;
	TestFalse(TEXT("nothing is while remote access is off"), McpRemoteConfig::NamesRemoteDoor(TEXT("abc123.example.test"), true, Off));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteConnectPathTest, "EngineWire.RemoteAccess.ConnectPathSpelling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteConnectPathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteConfigRulesTest;
	const FString Code = TEXT("Qx7SecretLinkCode_42-abcdef");
	FLogLines Log;
	const TCHAR* const Spellings[] = { TEXT("/connect/"), TEXT("/CONNECT/"), TEXT("/Connect/"), TEXT("/cOnNeCt/") };
	for (const TCHAR* Spelling : Spellings)
	{
		const FString Path = Spelling + Code;
		TestTrue(*FString::Printf(TEXT("'%s' is a connect link's path"), *Path), McpRemoteConfig::IsMcpPath(Path));
		TestEqual(TEXT("whose code starts after the prefix"), McpRemoteConfig::FindConnectCode(Path), 9);
		const FString Metadata = TEXT("/.well-known/oauth-protected-resource") + Path;
		for (const FString& Logged : { Path, Metadata })
		{
			{
				McpRemoteDoor::FScope Scope(true);
				FParsedHttpRequest Request;
				Request.Method = TEXT("GET");
				Request.Path = Logged;
				McpRemoteDoor::NoteRequest(Request);
				McpRemoteDoor::NoteStatus(401);
			}
			const FString Line = Log.TakeOne();
			TestTrue(*FString::Printf(TEXT("'%s' writes its line"), *Logged), Line.Contains(TEXT(" from the internet, answered 401")));
			TestTrue(TEXT("which keeps where the link was"), Line.Contains(FString(Spelling) + TEXT("...")));
			TestFalse(TEXT("and never its code"), Line.Contains(TEXT("Qx7Secret")));
		}
	}
	TestFalse(TEXT("a connect prefix further in is no link's path"), McpRemoteConfig::IsMcpPath(TEXT("/x/connect/") + Code));
	TestEqual(TEXT("though the log still hides what follows it"), McpRemoteConfig::FindConnectCode(TEXT("/x/CONNECT/") + Code), 11);
	TestEqual(TEXT("a path with no prefix has no code"), McpRemoteConfig::FindConnectCode(TEXT("/mcp")), static_cast<int32>(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNativePortTest, "EngineWire.RemoteAccess.NativePort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativePortTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("unset, Native MCP Port is the port"), McpNativePort::Resolve(3000, FString()), 3000);
	TestEqual(TEXT("MCP_NATIVE_PORT comes first"), McpNativePort::Resolve(3000, TEXT("3001")), 3001);
	TestEqual(TEXT("also over the project's own port"), McpNativePort::Resolve(0, TEXT("3002")), 3002);
	TestEqual(TEXT("which 0 still asks for without it"), McpNativePort::Resolve(0, FString()), 0);
	const TCHAR* const NotPorts[] = { TEXT("0"), TEXT("65536"), TEXT("-1"), TEXT("port"), TEXT(" ") };
	for (const TCHAR* Value : NotPorts)
	{
		int32 Port = 0;
		TestFalse(*FString::Printf(TEXT("MCP_NATIVE_PORT='%s' is not a port"), Value), McpNativePort::ParseOverride(Value, Port));
		TestEqual(TEXT("so Native MCP Port stays"), McpNativePort::Resolve(3000, Value), 3000);
	}
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
