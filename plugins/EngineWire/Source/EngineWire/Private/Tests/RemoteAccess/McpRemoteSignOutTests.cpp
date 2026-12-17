#include "MCP/RemoteAccess/McpRemoteAccess.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/AutomationTest.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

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
#endif
