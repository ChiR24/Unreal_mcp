#include "EngineWireRemoteAccessSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Tests/AutomationCommon.h"

// What an owner switches off holds at once: an app that registered itself can no longer sign in or renew, and a connect
// link made before remote access was switched off no longer signs anyone in when it is switched on again.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSwitchOffSelfRegisteredTest, "EngineWire.RemoteAccess.SwitchOff.SelfRegisteredApps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSwitchOffSelfRegisteredTest::RunTest(const FString& Parameters)
{
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	if (!McpRemoteConfig::Get().bDynamicRegistration)
	{
		AddInfo(TEXT("Allow Self-Registered Apps is off in this editor: no app can register to be switched off."));
		return true;
	}
	// The app registers into a registry of this test's own, so the editor's registered apps and its
	// Saved/MCP/remote-clients.json are neither added to nor evicted from, whichever way the test ends.
	TUniquePtr<FMcpRemoteTestClientRegistry> TestRegistry = MakeUnique<FMcpRemoteTestClientRegistry>();
	FParsedHttpRequest Request;
	Request.Method = TEXT("POST");
	Request.Path = TEXT("/oauth/register");
	Request.ContentType = TEXT("application/json");
	Request.Body = TEXT("{\"client_name\":\"Switch-off test\",\"redirect_uris\":[\"https://switch-off.example.test/callback\"],")
		TEXT("\"token_endpoint_auth_method\":\"none\"}");
	const FMcpRemoteReply Registered = McpRemoteClients::Register(Request);
	TSharedPtr<FJsonObject> Body;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Registered.Body), Body);
	const FString ClientId = Body.IsValid() ? Body->GetStringField(TEXT("client_id")) : FString();
	if (!TestEqual(TEXT("an app registers itself"), Registered.Status, 201) || !TestFalse(TEXT("with a client id"), ClientId.IsEmpty()))
	{
		return false;
	}
	FMcpRemoteClient Client;
	FString Error;
	TestTrue(TEXT("while the setting is on, its client id is taken"), McpRemoteClients::Resolve(ClientId, Client, Error));

	Settings->bAllowDynamicRegistration = false;
	McpRemoteConfig::NoteSettingsEdited();
	const bool bTakenWhenOff = McpRemoteClients::Resolve(ClientId, Client, Error);
	Settings->bAllowDynamicRegistration = true;
	McpRemoteConfig::NoteSettingsEdited();
	// Resolve is what both a sign-in (authorize) and a renewal (the token endpoint) ask first.
	TestFalse(TEXT("switched off, the app can neither sign in nor renew"), bTakenWhenOff);
	TestTrue(TEXT("and is told why"), Error.Contains(TEXT("Allow Self-Registered Apps")));
	TestTrue(TEXT("switched on again, it is taken again"), McpRemoteClients::Resolve(ClientId, Client, Error));
	TestRegistry.Reset();
	TestFalse(TEXT("the editor's own registry never had the test's app"), McpRemoteClients::FindRegistered(ClientId, Client));
	return true;
}

namespace
{
	/** Asks the door for its protected resource metadata and reads until the door ends the connection: true when this
	 *  editor's door answered (another program on the port is not it). The door closes first, so the port keeps that
	 *  connection for about a minute after (TIME_WAIT), as it does after any app's call. */
	bool McpDoorAnswers(int32 Port, const FString& Authority)
	{
		ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		TSharedPtr<FInternetAddr> Address;
		if (Sockets)
		{
			Address = Sockets->CreateInternetAddr();
		}
		bool bValid = false;
		if (Address.IsValid())
		{
			Address->SetIp(TEXT("127.0.0.1"), bValid);
			Address->SetPort(Port);
		}
		FSocket* Socket = bValid ? Sockets->CreateSocket(NAME_Stream, TEXT("McpDoorTest"), Address->GetProtocolType()) : nullptr;
		if (!Socket)
		{
			return false;
		}
		TArray<uint8> Reply;
		if (Socket->Connect(*Address))
		{
			const FTCHARToUTF8 Request(*FString::Printf(
				TEXT("GET /.well-known/oauth-protected-resource/mcp HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n"), *Authority));
			int32 Sent = 0;
			Socket->Send(reinterpret_cast<const uint8*>(Request.Get()), Request.Length(), Sent);
			const double Until = FPlatformTime::Seconds() + 3.0;
			uint8 Buffer[512];
			int32 Read = 0;
			while (FPlatformTime::Seconds() < Until && Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)))
			{
				if (!Socket->Recv(Buffer, sizeof(Buffer), Read))
				{
					break;   // the door ended the connection
				}
				Reply.Append(Buffer, Read);
			}
		}
		Socket->Close();
		Sockets->DestroySocket(Socket);
		if (Reply.Num() == 0)
		{
			return false;
		}
		const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Reply.GetData()), Reply.Num());
		return FString(Text.Length(), Text.Get()).Contains(TEXT("bearer_methods_supported"));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSwitchOffLinksTest, "EngineWire.RemoteAccess.SwitchOff.ConnectLinks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Switches remote access off for about three seconds (the transport's keepalive loop closes the door within one), also
// where ENGINEWIRE_REMOTE_URL switched it on; the door listens again within a second of being switched on, although its
// port still holds the connections it closed. Where another program holds the port, the link still ends.
bool FMcpRemoteSwitchOffLinksTest::RunTest(const FString& Parameters)
{
	if (!McpRemoteConfig::Get().bEnabled)
	{
		AddInfo(TEXT("Remote access is not on here, so it cannot be switched off and on."));
		return true;
	}
	// The links live in a store of the test's own, in place of the owner's on this thread for each step: switching off
	// here ends the test's link, and the owner's links stay as they were.
	const TSharedRef<McpRemoteStore::FTestStore> Store = MakeShared<McpRemoteStore::FTestStore>();
	const McpRemoteStore::FTestScope Isolated(Store);
	FMcpRemoteChoice Choice;
	Choice.Scopes = { TEXT("read") };
	const FString Code = McpRemoteStore::CreateLink(Choice, 300);
	if (!TestTrue(TEXT("a connect link is live"), McpRemoteStore::PeekLink(Code)))
	{
		return false;
	}
	const int32 Port = McpRemoteConfig::Get().Port;
	const FString Authority = McpRemoteConfig::Get().Authority;
	const bool bDoorUp = McpDoorAnswers(Port, Authority);
	if (!bDoorUp)
	{
		AddInfo(TEXT("This editor's door does not answer here (another program may hold its port): only the link is checked."));
	}
	// Off as the owner switches it off (also what ENGINEWIRE_REMOTE_URL allowed for this run), then back as it was.
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	const bool bWasAllowed = Settings->bAllowRemoteClients;
	const bool bWasThisRun = Settings->bAllowRemoteClientsThisRun;
	Settings->bAllowRemoteClients = false;
	Settings->bAllowRemoteClientsThisRun = false;
	McpRemoteConfig::NoteSettingsEdited();
	ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(3.0f));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Store, Code, Port, Authority, bDoorUp, bWasAllowed, bWasThisRun]() {
		const McpRemoteStore::FTestScope Step(Store);
		if (bDoorUp)
		{
			TestFalse(TEXT("switched off, the door answers no one"), McpDoorAnswers(Port, Authority));
		}
		UEngineWireRemoteAccessSettings* Restored = GetMutableDefault<UEngineWireRemoteAccessSettings>();
		Restored->bAllowRemoteClients = bWasAllowed;
		Restored->bAllowRemoteClientsThisRun = bWasThisRun;
		McpRemoteConfig::NoteSettingsEdited();
		TestFalse(TEXT("switching remote access off ended the link"), McpRemoteStore::PeekLink(Code));
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(3.0f));
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Store, Code, Port, Authority, bDoorUp]() {
		const McpRemoteStore::FTestScope Step(Store);
		TestTrue(TEXT("remote access is on again"), McpRemoteConfig::Get().bEnabled);
		if (bDoorUp)
		{
			TestTrue(TEXT("and its door answers again"), McpDoorAnswers(Port, Authority));
		}
		TestFalse(TEXT("and the old link stays ended"), McpRemoteStore::PeekLink(Code));
		const FString Fresh = McpRemoteStore::CreateLink(FMcpRemoteChoice{ { TEXT("read") }, {} }, 60);
		TestTrue(TEXT("while a new link works"), McpRemoteStore::PeekLink(Fresh));
		return true;
	}));
	return true;
}
#endif
