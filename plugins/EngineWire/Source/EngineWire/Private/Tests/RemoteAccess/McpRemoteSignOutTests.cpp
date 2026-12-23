#include "MCP/RemoteAccess/McpRemoteAccess.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Security/McpPrequeueGate.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/AutomationTest.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"

// Who may still act among the apps that came in from outside (McpRemoteAccess::Admits), the rule by which the transport
// ends an app's sessions, streams and calls: signed out, or remote access or its way in switched off, it may not; a
// public address missing for now (the built-in tunnel reconnecting) takes nothing away.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignOutAdmitsTest, "EngineWire.RemoteAccess.SignOut.Admits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignOutAdmitsTest::RunTest(const FString& Parameters)
{
	// The app signs in to a store of the test's own: the owner's sign-ins are neither read nor changed.
	const TSharedRef<McpRemoteStore::FTestStore> Store = MakeShared<McpRemoteStore::FTestStore>();
	const McpRemoteStore::FTestScope Isolated(Store);
	const FString ClientId = McpRemoteSignInTest::NewClientId();
	FMcpRemoteTokens Tokens;
	if (!TestTrue(TEXT("an app signs in"), McpRemoteSignInTest::SignedInAt(ClientId, TEXT("https://signout.example.test/mcp"), Tokens)))
	{
		return false;
	}
	FString GrantId;
	for (const FMcpRemoteGrant& Grant : McpRemoteStore::ListGrants())
	{
		GrantId = Grant.ClientId == ClientId ? Grant.Id : GrantId;
	}
	const FString App = TEXT("oauth:") + GrantId;
	const FString Key = TEXT("scoped:signout-test");

	FMcpRemoteConfig On;
	On.bAsked = true;
	On.bEnabled = true;
	On.bOAuth = true;
	On.bScopedTokens = true;
	TestTrue(TEXT("a signed-in app may act"), McpRemoteAccess::Admits(On, App));
	TestTrue(TEXT("so may a scoped token while scoped tokens are accepted"), McpRemoteAccess::Admits(On, Key));
	TestFalse(TEXT("nobody, or the capability token, never"),
		McpRemoteAccess::Admits(On, FString()) || McpRemoteAccess::Admits(On, TEXT("capability")));

	FMcpRemoteConfig Reconnecting = On;
	Reconnecting.bEnabled = false;
	Reconnecting.Problem = TEXT("Waiting for the built-in tunnel's public address.");
	TestTrue(TEXT("a tunnel reconnecting takes nothing away"),
		McpRemoteAccess::Admits(Reconnecting, App) && McpRemoteAccess::Admits(Reconnecting, Key));

	FMcpRemoteConfig Off = On;
	Off.bAsked = false;
	Off.bEnabled = false;
	TestFalse(TEXT("remote access switched off, no app may act"),
		McpRemoteAccess::Admits(Off, App) || McpRemoteAccess::Admits(Off, Key));

	FMcpRemoteConfig NoOAuth = On;
	NoOAuth.bOAuth = false;
	TestFalse(TEXT("OAuth sign-in switched off, an app signed in through it may not act"), McpRemoteAccess::Admits(NoOAuth, App));
	TestTrue(TEXT("and a scoped token still may"), McpRemoteAccess::Admits(NoOAuth, Key));
	FMcpRemoteConfig NoKeys = On;
	NoKeys.bScopedTokens = false;
	TestFalse(TEXT("scoped tokens switched off, a scoped token may not act"), McpRemoteAccess::Admits(NoKeys, Key));
	TestTrue(TEXT("and a signed-in app still may"), McpRemoteAccess::Admits(NoKeys, App));

	TestTrue(TEXT("the owner signs the app out"), McpRemoteStore::RevokeGrant(GrantId));
	TestFalse(TEXT("signed out, it may no longer act"), McpRemoteAccess::Admits(On, App));
	Store->Restart();
	TestFalse(TEXT("nor after an editor restart"), McpRemoteAccess::Admits(On, App));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignOutQueuedTest, "EngineWire.RemoteAccess.SignOut.QueuedCall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A call let in while its app was signed in, and still waiting for the game thread when the app is signed out, never
// runs: the queue asks again as it takes each call, whatever signed the app out and on which thread.
bool FMcpRemoteSignOutQueuedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bAsked || !Config.bOAuth || McpRemoteConfig::SettingsUnderTest())
	{
		AddWarning(TEXT("Not checked: remote access with OAuth sign-in is off in this editor, so no app may act at all."));
		return true;
	}
	const McpRemoteStore::FTestScope Isolated;
	const FString ClientId = McpRemoteSignInTest::NewClientId();
	FMcpRemoteTokens Tokens;
	if (!TestTrue(TEXT("an app signs in"), McpRemoteSignInTest::SignedInAt(ClientId, TEXT("https://signout.example.test/mcp"), Tokens)))
	{
		return false;
	}
	const FString GrantId = McpRemoteStore::ListGrants()[0].Id;
	FMcpCapabilityPrincipal App;
	App.Identity = TEXT("oauth:") + GrantId;
	App.bRemote = true;
	App.bAuthenticated = true;
	FMcpCapabilityPrincipal Local = App;
	Local.Identity = TEXT("capability");
	Local.bRemote = false;

	UEngineWireSubsystem* Subsystem = NewObject<UEngineWireSubsystem>();
	TArray<FString> Ran;
	Subsystem->RegisterHandler(TEXT("signout_fixture"), [&Ran](const FString& RequestId, const FString&,
		const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>)
	{
		Ran.Add(RequestId);
		if (RequestId == TEXT("signout-first"))
		{
			McpRemoteStore::RevokeGrant(McpRemoteStore::ListGrants()[0].Id);  // the call before the app's last signs it out
		}
		return true;
	});
	const auto Queue = [this, Subsystem](const TCHAR* Id, const FMcpCapabilityPrincipal& Caller)
	{
		McpPrequeueGate::RememberRequestPrincipal(Id, Caller);
		TestTrue(FString::Printf(TEXT("%s waits"), Id), Subsystem->QueueAutomationRequest(Id, TEXT("signout_fixture"),
			MakeShared<FJsonObject>(), nullptr, ERequestOrigin::WebSocket) == EAutomationQueueRejection::None);
	};
	const TArray<FString> Ids = { TEXT("signout-app"), TEXT("signout-first"), TEXT("signout-late"), TEXT("signout-local") };
	Queue(TEXT("signout-app"), App);
	Queue(TEXT("signout-first"), Local);
	Queue(TEXT("signout-late"), App);
	Queue(TEXT("signout-local"), Local);
	for (int32 Turn = 0; Turn < 4; ++Turn)
	{
		Subsystem->ProcessPendingAutomationRequests();
	}
	for (const FString& Id : Ids)
	{
		McpPrequeueGate::ForgetRequestPrincipal(Id);
	}
	TestTrue(TEXT("a signed-in app's call runs"), Ran.Contains(TEXT("signout-app")));
	TestFalse(TEXT("one still waiting when it is signed out does not"), Ran.Contains(TEXT("signout-late")));
	TestTrue(TEXT("and another caller's still does"), Ran.Contains(TEXT("signout-local")));
	return true;
}
#endif
