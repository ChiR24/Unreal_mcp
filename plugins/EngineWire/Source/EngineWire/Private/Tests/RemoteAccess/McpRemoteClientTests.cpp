// McpRemoteClientTests.cpp — how the authorization server treats the apps that sign in: the name an app gives is shown
// and logged as one line, and a client with a secret authenticates only the way it registered. Every case builds its
// own values and never reaches the editor's grants, clients or files.

#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteClientNameTest,
	"EngineWire.RemoteAccess.Clients.Names",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteClientNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("a plain name is kept"), McpRemoteClients::PrintableName(TEXT("Claude")), FString(TEXT("Claude")));
	TestEqual(TEXT("and trimmed"), McpRemoteClients::PrintableName(TEXT("  ChatGPT \t")), FString(TEXT("ChatGPT")));
	const FString Forged = McpRemoteClients::PrintableName(TEXT("App\r\nLogMcpRemoteAccess: Warning: approved\n"));
	TestFalse(TEXT("a line break never reaches the log"), Forged.Contains(TEXT("\n")) || Forged.Contains(TEXT("\r")));
	TestEqual(TEXT("each control character becomes a space"), Forged, FString(TEXT("App  LogMcpRemoteAccess: Warning: approved")));
	FString Separators = TEXT("A");
	for (const uint32 Code : { 0x7Fu, 0x85u, 0x9Bu, 0x2028u, 0x2029u })
	{
		Separators.AppendChar(static_cast<TCHAR>(Code));
	}
	Separators.AppendChar(TEXT('B'));
	TestEqual(TEXT("DEL, C1 controls and Unicode line separators too"), McpRemoteClients::PrintableName(Separators),
		FString(TEXT("A     B")));
	TestEqual(TEXT("a name is at most 100 characters"), McpRemoteClients::PrintableName(FString::ChrN(300, TEXT('x'))).Len(), 100);
	TestTrue(TEXT("a name of control characters only is empty (the caller names the app by its host)"),
		McpRemoteClients::PrintableName(TEXT("\n\r\t\x1b")).IsEmpty());
	TestEqual(TEXT("letters beyond ASCII are kept"), McpRemoteClients::PrintableName(TEXT("Café アプリ")),
		FString(TEXT("Café アプリ")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteClientSecretMethodTest,
	"EngineWire.RemoteAccess.Clients.SecretMethod",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteClientSecretMethodTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpRemoteClient Client;
	Client.ClientId = TEXT("ewd_methodtest");
	Client.SecretHash = McpRemoteCrypto::HashOf(TEXT("ews_right"));
	Client.bSelfRegistered = true;
	const TMap<FString, FString> InBody = { { TEXT("client_id"), Client.ClientId }, { TEXT("client_secret"), TEXT("ews_right") } };
	const TMap<FString, FString> IdOnly = { { TEXT("client_id"), Client.ClientId } };
	const FString Basic = TEXT("Basic ") + FBase64::Encode(Client.ClientId + TEXT(":ews_right"));
	const FString WrongBasic = TEXT("Basic ") + FBase64::Encode(Client.ClientId + TEXT(":ews_wrong"));
	FString Error;

	Client.AuthMethod = TEXT("client_secret_basic");
	TestTrue(TEXT("client_secret_basic: the secret with HTTP Basic is taken"), McpRemoteClients::Authenticate(Client, IdOnly, Basic, Error));
	TestFalse(TEXT("client_secret_basic: the same secret in the body is refused"),
		McpRemoteClients::Authenticate(Client, InBody, FString(), Error));
	TestTrue(TEXT("and told which way to send it"), Error.Contains(TEXT("client_secret_basic")));
	TestFalse(TEXT("client_secret_basic: a wrong secret is refused"), McpRemoteClients::Authenticate(Client, IdOnly, WrongBasic, Error));

	Client.AuthMethod = TEXT("client_secret_post");
	TestTrue(TEXT("client_secret_post: the secret in the body is taken"), McpRemoteClients::Authenticate(Client, InBody, FString(), Error));
	TestFalse(TEXT("client_secret_post: the same secret with HTTP Basic is refused"),
		McpRemoteClients::Authenticate(Client, IdOnly, Basic, Error));
	TestTrue(TEXT("and told which way to send it"), Error.Contains(TEXT("client_secret_post")));
	TestFalse(TEXT("client_secret_post: no secret is refused"), McpRemoteClients::Authenticate(Client, IdOnly, FString(), Error));

	for (const TCHAR* Method : { TEXT("client_secret_basic"), TEXT("client_secret_post") })
	{
		Client.AuthMethod = Method;
		TestFalse(FString::Printf(TEXT("%s: a request using both ways is refused"), Method),
			McpRemoteClients::Authenticate(Client, InBody, Basic, Error));
		TestTrue(TEXT("as more than one way"), Error.Contains(TEXT("more than one way")));
	}

	Client.AuthMethod = TEXT("none");
	TestTrue(TEXT("a public client sends no secret"), McpRemoteClients::Authenticate(Client, IdOnly, FString(), Error));
	TestFalse(TEXT("and may not send one"), McpRemoteClients::Authenticate(Client, InBody, FString(), Error));

	Client.AuthMethod = TEXT("client_secret_jwt");
	TestFalse(TEXT("a method this server does not take is refused"), McpRemoteClients::Authenticate(Client, InBody, FString(), Error));
	return true;
}
#endif
