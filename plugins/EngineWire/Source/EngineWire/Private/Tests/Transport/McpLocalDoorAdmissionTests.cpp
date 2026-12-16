// McpLocalDoorAdmissionTests.cpp — who the local MCP port answers. Rules: which header names mean a request was
// forwarded, which requests the door turns away before it looks at a token, and which Content-Type a POST may carry.
// Live: the same over a real loopback connection to this editor's own port, as a browser page, a tunnel and a client
// would send them. The capability token is read from the store, sent only to that port and never logged.

#include "MCP/RemoteAccess/McpRemoteAccess.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "MCP/Transport/McpNativeTransportHttpBody.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace McpLocalDoorTest
{
/** Whether the local door turns the request away before any token is checked. */
bool DoorRefuses(const TCHAR* HostHeader, bool bForwarded, bool bTokenPresented)
{
	FParsedHttpRequest Asked;
	Asked.Method = TEXT("POST");
	Asked.Path = TEXT("/mcp");
	Asked.Host = HostHeader;
	Asked.bForwarded = bForwarded;
	FMcpRemoteReply Answer;
	const bool bRefused = McpRemoteAccess::RefuseOnLocalDoor(Asked, bTokenPresented, Answer);
	return bRefused && Answer.Status == 421;
}

/** A POST to /mcp as a client writes it: the Host named, the extra header lines given, the body counted. */
FString PostTo(const FString& HostHeader, const TArray<FString>& HeaderLines, const FString& Body)
{
	FString Text = FString::Printf(TEXT("POST /mcp HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n")
		TEXT("Accept: application/json, text/event-stream\r\n"), *HostHeader);
	for (const FString& Line : HeaderLines)
	{
		Text += Line + TEXT("\r\n");
	}
	return Text + FString::Printf(TEXT("Content-Length: %d\r\n\r\n%s"), FTCHARToUTF8(*Body).Length(), *Body);
}

/** Sends one request to 127.0.0.1:DoorPort over a real connection and answers the reply's status code (0 when nothing
 *  answered in five seconds). The door ends the connection after its reply. */
int32 StatusOf(int32 DoorPort, const FString& RequestText)
{
	ISocketSubsystem* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TSharedPtr<FInternetAddr> Where = Subsystem ? Subsystem->CreateInternetAddr() : TSharedPtr<FInternetAddr>();
	bool bValid = false;
	if (Where.IsValid())
	{
		Where->SetIp(TEXT("127.0.0.1"), bValid);
		Where->SetPort(DoorPort);
	}
	FSocket* Line = bValid ? Subsystem->CreateSocket(NAME_Stream, TEXT("McpLocalDoorTest"), Where->GetProtocolType()) : nullptr;
	if (!Line)
	{
		return 0;
	}
	TArray<uint8> Got;
	if (Line->Connect(*Where))
	{
		const FTCHARToUTF8 Bytes(*RequestText);
		int32 Sent = 0;
		Line->Send(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length(), Sent);
		const double GiveUp = FPlatformTime::Seconds() + 5.0;
		uint8 Chunk[1024];
		while (FPlatformTime::Seconds() < GiveUp)
		{
			if (!Line->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)))
			{
				continue;
			}
			int32 Count = 0;
			if (!Line->Recv(Chunk, sizeof(Chunk), Count) || Count <= 0)
			{
				break;   // the door ended the connection
			}
			Got.Append(Chunk, Count);
		}
	}
	Line->Close();
	Subsystem->DestroySocket(Line);
	// "HTTP/1.1 421 Misdirected Request": the second word.
	const FUTF8ToTCHAR Head(reinterpret_cast<const ANSICHAR*>(Got.GetData()), FMath::Min(Got.Num(), 48));
	TArray<FString> Words;
	FString(Head.Length(), Head.Get()).ParseIntoArrayWS(Words);
	return Words.Num() >= 2 ? FCString::Atoi(*Words[1]) : 0;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLocalDoorRulesTest, "EngineWire.Transport.LocalDoor.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLocalDoorRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpLocalDoorTest;

	// A header a proxy or tunnel adds marks the request forwarded, in any letter case; a client's own headers do not.
	const TCHAR* const Forwarding[] = { TEXT("Forwarded"), TEXT("Via"), TEXT("via"), TEXT("X-Forwarded-For"), TEXT("x-forwarded-for"),
		TEXT("X-Forwarded-Host"), TEXT("X-Forwarded-Proto"), TEXT("X-Forwarded-Port"), TEXT("X-Forwarded-Server"), TEXT("X-Forwarded-Prefix"),
		TEXT("X-Real-IP"), TEXT("X-Client-IP"), TEXT("X-Original-Host"), TEXT("X-Original-Forwarded-For"), TEXT("CF-Connecting-IP"),
		TEXT("True-Client-IP"), TEXT("Fastly-Client-IP"), TEXT("Fly-Client-IP"), TEXT("X-Envoy-External-Address"), TEXT("X-Azure-ClientIP") };
	for (const TCHAR* Name : Forwarding)
	{
		TestTrue(*FString::Printf(TEXT("'%s' marks a request forwarded"), Name), McpRemoteConfig::IsForwardingHeader(Name));
	}
	const TCHAR* const OwnHeaders[] = { TEXT("Host"), TEXT("Origin"), TEXT("Accept"), TEXT("Content-Type"), TEXT("Content-Length"),
		TEXT("User-Agent"), TEXT("Connection"), TEXT("Authorization"), TEXT("X-MCP-Capability-Token"), TEXT("Mcp-Session-Id"),
		TEXT("MCP-Protocol-Version"), TEXT("X-Forwarded"), TEXT("Forwarded-For"), TEXT("Viaduct"), TEXT("X-Request-Id"), TEXT("") };
	for (const TCHAR* Name : OwnHeaders)
	{
		TestFalse(*FString::Printf(TEXT("'%s' does not"), Name), McpRemoteConfig::IsForwardingHeader(Name));
	}

	// Token-free, the door hears only a request that names this machine and came straight to it.
	TestFalse(TEXT("a local client naming this machine is heard"), DoorRefuses(TEXT("127.0.0.1:3000"), false, false));
	TestFalse(TEXT("by name too"), DoorRefuses(TEXT("localhost:3000"), false, false));
	TestFalse(TEXT("and over IPv6"), DoorRefuses(TEXT("[::1]:3000"), false, false));
	TestTrue(TEXT("a page that re-pointed its own name here is not"), DoorRefuses(TEXT("evil.example.test:3000"), false, false));
	TestTrue(TEXT("nor a name that only starts like this machine's"), DoorRefuses(TEXT("localhost.evil.example.test"), false, false));
	TestTrue(TEXT("nor a loopback name followed by something that is no port"), DoorRefuses(TEXT("localhost:evil.example.test"), false, false));
	TestTrue(TEXT("nor one after a bracket"), DoorRefuses(TEXT("[::1]evil.example.test"), false, false));
	TestTrue(TEXT("nor the machine's address on the network"), DoorRefuses(TEXT("192.168.1.10:3000"), false, false));
	TestTrue(TEXT("nor a request that names no host at all"), DoorRefuses(TEXT(""), false, false));
	TestTrue(TEXT("nor a request a proxy or tunnel passed on, whatever it names"), DoorRefuses(TEXT("127.0.0.1:3000"), true, false));
	// With a token presented the door leaves the judgement to the token check: a tunnel in front sends the token.
	TestFalse(TEXT("a request with a token is passed on to the token check, forwarded"), DoorRefuses(TEXT("127.0.0.1:3000"), true, true));
	TestFalse(TEXT("and under another name"), DoorRefuses(TEXT("evil.example.test"), false, true));

	// A POST's body is JSON by its media type, the text before any ';', whole and in any letter case.
	const TCHAR* const Json[] = { TEXT("application/json"), TEXT("Application/JSON"), TEXT("application/json; charset=utf-8"),
		TEXT("application/json;charset=UTF-8"), TEXT("  application/json  "), TEXT("application/json ; charset=utf-8"),
		TEXT("application/json; text/plain") };
	for (const TCHAR* Type : Json)
	{
		TestTrue(*FString::Printf(TEXT("'%s' is JSON"), Type), McpHttpBody::IsJsonContentType(Type));
	}
	// What a page of another site can send without asking first (a form, text/plain, with whatever it likes after the
	// ';'), no type at all, and types that only resemble JSON.
	const TCHAR* const NotJson[] = { TEXT(""), TEXT("text/plain"), TEXT("text/plain; application/json"), TEXT("text/plain;application/json"),
		TEXT("text/plain; charset=application/json"), TEXT("application/x-www-form-urlencoded"), TEXT("multipart/form-data; boundary=application/json"),
		TEXT("application/jsonx"), TEXT("application/json-rpc"), TEXT("application/vnd.api+json"), TEXT("text/json"), TEXT("json"),
		TEXT("application/json, text/plain"), TEXT("text/plain, application/json"), TEXT("application / json"), TEXT("application/json\ttext/plain"),
		TEXT("*/*"), TEXT("application/*"), TEXT(";application/json") };
	for (const TCHAR* Type : NotJson)
	{
		TestFalse(*FString::Printf(TEXT("'%s' is not JSON"), Type), McpHttpBody::IsJsonContentType(Type));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLocalDoorLiveTest, "EngineWire.Transport.LocalDoor.Live",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLocalDoorLiveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpLocalDoorTest;
	const UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	const int32 DoorPort = Bridge && Bridge->NativeTransport && Bridge->NativeTransport->IsRunning()
		? Bridge->NativeTransport->GetListenPort() : 0;
	if (DoorPort == 0)
	{
		AddInfo(TEXT("Native MCP is not serving in this editor: there is no local door to ask."));
		return true;
	}
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const FString Token = McpCapabilityTokenStore::ResolveEffectiveToken(Settings, /*bAutoGenerate=*/false);
	const FString Self = FString::Printf(TEXT("127.0.0.1:%d"), DoorPort);
	const FString Elsewhere = FString::Printf(TEXT("evil.example.test:%d"), DoorPort);
	// A call that needs no session and changes nothing: what is refused below is refused for its headers alone.
	const FString Discover = TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\"}");
	const FString JsonType = TEXT("Content-Type: application/json");

	// Before any token: who the door hears.
	TestEqual(TEXT("a page that re-pointed its own name at this machine names itself: turned away"),
		StatusOf(DoorPort, PostTo(Elsewhere, { JsonType, TEXT("Origin: http://") + Elsewhere }, Discover)), 421);
	TestEqual(TEXT("so is any other machine's name"), StatusOf(DoorPort, PostTo(TEXT("editor.example.test"), { JsonType }, Discover)), 421);
	TestEqual(TEXT("and a loopback name followed by what is no port"),
		StatusOf(DoorPort, PostTo(TEXT("localhost:evil.example.test"), { JsonType }, Discover)), 421);
	TestEqual(TEXT("and a request that names no host"), StatusOf(DoorPort, PostTo(FString(), { JsonType }, Discover)), 421);
	TestEqual(TEXT("a request a tunnel passed on, naming this machine"),
		StatusOf(DoorPort, PostTo(Self, { JsonType, TEXT("X-Forwarded-For: 203.0.113.7") }, Discover)), 421);
	TestEqual(TEXT("or a proxy that only says it is one"), StatusOf(DoorPort, PostTo(Self, { JsonType, TEXT("Via: 1.1 edge") }, Discover)), 421);
	TestEqual(TEXT("a page of another site that says where it is from"),
		StatusOf(DoorPort, PostTo(Self, { JsonType, TEXT("Origin: http://evil.example.test") }, Discover)), 403);
	TestEqual(TEXT("or that hides it"), StatusOf(DoorPort, PostTo(Self, { JsonType, TEXT("Origin: null") }, Discover)), 403);

	if (Settings && Settings->bRequireCapabilityToken)
	{
		AddExpectedError(TEXT("Capability token mismatch"), EAutomationExpectedErrorFlags::Contains, 0); // each refused token is logged
		TestEqual(TEXT("a client on this machine without the token"), StatusOf(DoorPort, PostTo(Self, { JsonType }, Discover)), 401);
		TestEqual(TEXT("or with a wrong one"),
			StatusOf(DoorPort, PostTo(Self, { JsonType, TEXT("X-MCP-Capability-Token: not-this-editors-token") }, Discover)), 401);
		TestEqual(TEXT("a wrong token buys another name no hearing either"),
			StatusOf(DoorPort, PostTo(Elsewhere, { JsonType, TEXT("X-MCP-Capability-Token: not-this-editors-token") }, Discover)), 401);
		GLog->FlushThreadedLogs();   // the door logs from its own threads: its lines belong to this test
		if (Token.IsEmpty())
		{
			AddInfo(TEXT("This editor has no capability token yet: the content-type checks need one and were not run."));
			return true;
		}
	}
	// As the caller this editor serves: with its token when it has one.
	const auto Mine = [&Token](TArray<FString> HeaderLines)
	{
		if (!Token.IsEmpty())
		{
			HeaderLines.Add(TEXT("X-MCP-Capability-Token: ") + Token);
		}
		return HeaderLines;
	};
	TestEqual(TEXT("a client that says JSON is answered"), StatusOf(DoorPort, PostTo(Self, Mine({ JsonType }), Discover)), 200);
	TestEqual(TEXT("with a charset too"),
		StatusOf(DoorPort, PostTo(Self, Mine({ TEXT("Content-Type: application/json; charset=utf-8") }), Discover)), 200);
	// What a browser can be made to send by a page of another site without asking first is never JSON.
	TestEqual(TEXT("the same body as text/plain is not"), StatusOf(DoorPort, PostTo(Self, Mine({ TEXT("Content-Type: text/plain") }), Discover)), 415);
	TestEqual(TEXT("nor as text/plain that mentions JSON"),
		StatusOf(DoorPort, PostTo(Self, Mine({ TEXT("Content-Type: text/plain; application/json") }), Discover)), 415);
	TestEqual(TEXT("nor as a form"),
		StatusOf(DoorPort, PostTo(Self, Mine({ TEXT("Content-Type: application/x-www-form-urlencoded") }), Discover)), 415);
	TestEqual(TEXT("nor with no type at all"), StatusOf(DoorPort, PostTo(Self, Mine({}), Discover)), 415);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
