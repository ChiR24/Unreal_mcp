// McpRemoteTokenRulesTests.cpp — what the token and revocation endpoints go by when something is not as usual: a client
// document fetched earlier names no keys, a sign-out that could not be saved is tried again, an expired sign-in ends
// whatever address the app names, and an app is signing in until its code is exchanged or past its minute. Each case
// runs on a store of its own (McpRemoteStore::FTestScope).

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteEarlierDocumentTest, "EngineWire.RemoteAccess.Clients.EarlierDocument",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteEarlierDocumentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpRemoteClient Client;
	Client.ClientId = McpRemoteSignInTest::NewClientId();
	Client.AuthMethod = TEXT("private_key_jwt");
	Client.Jwks = McpRemoteHttp::ParseJsonObject(TEXT("{\"keys\":[]}"));
	const TMap<FString, FString> Signed = { { TEXT("client_id"), Client.ClientId },
		{ TEXT("client_assertion_type"), TEXT("urn:ietf:params:oauth:client-assertion-type:jwt-bearer") },
		{ TEXT("client_assertion"), TEXT("eyJhbGciOiJSUzI1NiJ9.e30.c2ln") } };
	FString Error;
	bool bTemporary = true;
	TestFalse(TEXT("an assertion none of the app's keys made is refused"),
		McpRemoteClients::Authenticate(Client, Signed, FString(), Error, &bTemporary));
	TestFalse(TEXT("as the app's failure"), bTemporary);
	// The app may have taken a leaked key out of its document since the editor last fetched it.
	Client.bEarlierDocument = true;
	TestFalse(TEXT("with only an earlier document to go by, no assertion is checked against its keys"),
		McpRemoteClients::Authenticate(Client, Signed, FString(), Error, &bTemporary));
	TestTrue(FString::Printf(TEXT("the app tries again later (%s)"), *Error), bTemporary && Error.Contains(TEXT("could not be fetched")));
	Client.JwksUri = TEXT("https://app.example.test/keys.json");
	Client.Jwks.Reset();
	TestFalse(TEXT("nor is the key address it named fetched"),
		McpRemoteClients::Authenticate(Client, Signed, FString(), Error, &bTemporary));
	TestTrue(TEXT("which may have changed too"), bTemporary && Error.Contains(TEXT("metadata document")));
	Client.AuthMethod = TEXT("none");
	TestTrue(TEXT("a public app, which has no key, goes on with it"), McpRemoteClients::Authenticate(Client,
		{ { TEXT("client_id"), Client.ClientId } }, FString(), Error, &bTemporary) && !bTemporary);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteRevokeAgainTest, "EngineWire.RemoteAccess.SignOut.RevokeAgain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteRevokeAgainTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bOAuth || !Config.bDynamicRegistration)
	{
		AddWarning(TEXT("Not checked: self-registered apps are off in this editor."));
		return true;
	}
	const FMcpRemoteTestClientRegistry Registry;
	const McpRemoteStore::FTestScope Isolated;
	McpRemoteStore::FTestStore& Store = Isolated.GetStore();
	FParsedHttpRequest Register;
	Register.Method = TEXT("POST");
	Register.ContentType = TEXT("application/json");
	Register.Body = FString::Printf(TEXT("{\"client_name\":\"Revoke again\",\"redirect_uris\":[\"%s\"],")
		TEXT("\"token_endpoint_auth_method\":\"none\"}"), McpRemoteSignInTest::Redirect);
	const TSharedPtr<FJsonObject> Registered = McpRemoteHttp::ParseJsonObject(McpRemoteClients::Register(Register).Body);
	const FString Client = Registered.IsValid() ? McpRemoteHttp::Str(*Registered, TEXT("client_id")) : FString();
	FMcpRemoteTokens Tokens;
	if (!TestTrue(TEXT("a registered app signs in"), !Client.IsEmpty()
		&& McpRemoteSignInTest::SignedInAt(Client, TEXT("https://editor.example.test/mcp"), Tokens)))
	{
		return false;
	}
	// Signed out while the grants file could be neither written nor deleted: out of use, and still to be saved.
	McpRemoteStoreDetail::FState& State = Store.Get();
	FMcpRemoteGrant Grant = State.Grants.CreateConstIterator().Value();
	State.Grants.Empty();
	State.Revoked.Add(Grant.Id, Grant);
	TestFalse(TEXT("its refresh token renews nothing"), McpRemoteStore::IsIssued(TEXT("refresh_token"), Tokens.RefreshToken));

	FParsedHttpRequest Revoke;
	Revoke.Method = TEXT("POST");
	Revoke.ContentType = TEXT("application/x-www-form-urlencoded");
	Revoke.Body = FString::Printf(TEXT("token=%s&client_id=%s"), *Tokens.RefreshToken, *Client);
	TestEqual(TEXT("the app revokes it again, as the 503 told it to"), McpRemoteEndpoints::Revoke(Revoke).Status, 200);
	TestEqual(TEXT("which saves the sign-out"), State.Revoked.Num(), 0);
	Store.Restart();
	TestFalse(TEXT("so a restart does not bring the app back"), McpRemoteSignInTest::HasGrantFor(Client));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteExpiredFirstTest, "EngineWire.RemoteAccess.SignIn.ExpiredFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteExpiredFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled)
	{
		AddWarning(TEXT("Not checked: remote access is off in this editor, so no sign-in can be at its address."));
		return true;
	}
	const McpRemoteStore::FTestScope Isolated;
	const FString Client = McpRemoteSignInTest::NewClientId();
	FMcpRemoteTokens Tokens;
	if (!TestTrue(TEXT("an app signs in"), McpRemoteSignInTest::SignedInAt(Client, Config.ResourceUrl(), Tokens)))
	{
		return false;
	}
	for (TPair<FString, FMcpRemoteGrant>& Pair : Isolated.GetStore().Get().Grants)
	{
		Pair.Value.LastUsedAt -= Config.SignInSeconds + 60;
	}
	FMcpRemoteTokens Next;
	FMcpRemoteTokenError Error;
	TestFalse(TEXT("unused past the sign-in days, it does not renew, also for an address named wrongly"),
		McpRemoteStore::Refresh(Tokens.RefreshToken, Client, Config.ResourceUrl() + TEXT("/"), {}, Next, Error));
	TestTrue(TEXT("as a sign-in that expired"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidGrant);
	TestFalse(TEXT("and it ends"), McpRemoteSignInTest::HasGrantFor(Client));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSigningInTest, "EngineWire.RemoteAccess.SignIn.InProgress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A registered app keeps its registration while it signs in, up to the exchange that makes it a signed-in app.
bool FMcpRemoteSigningInTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const McpRemoteStore::FTestScope Isolated;
	const FString Resource = TEXT("https://editor.example.test/mcp");
	const FString Client = NewClientId();
	const auto Signing = [] { return McpRemoteStore::SigningInClients().Num(); };
	const FString Denied = OpenSignIn(Client, Resource);
	TestEqual(TEXT("a sign-in on the approval page is in progress"), Signing(), 1);
	McpRemoteStore::AskOwner(Denied, ReadWriteIn(TEXT("/Game")));
	TestEqual(TEXT("so is one waiting for the owner"), Signing(), 1);
	McpRemoteStore::Deny(Denied);
	TestEqual(TEXT("one the owner denied is not"), Signing(), 0);

	const FString Id = OpenSignIn(Client, Resource);
	McpRemoteStore::Approve(Id, TEXT("editor"), ReadWriteIn(TEXT("/Game")));
	FMcpRemotePending Taken;
	McpRemoteStore::TakeCode(Id, Taken);
	TestEqual(TEXT("one approved, its code handed to the app, is until the app exchanges it"), Signing(), 1);
	FMcpRemoteTokens Tokens;
	FMcpRemoteTokenError Error;
	TestTrue(TEXT("the app exchanges it"), McpRemoteStore::RedeemCode(Taken.Code, Client, Redirect, RfcVerifier, Resource, Tokens, Error));
	TestEqual(TEXT("then it is signed in, not signing in"), Signing(), 0);

	ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game")));
	for (TPair<FString, McpRemoteStoreDetail::FCode>& Pair : Isolated.GetStore().Get().Codes)
	{
		Pair.Value.Expires = McpRemoteStoreDetail::FDeadline::In(-1.0);
	}
	TestEqual(TEXT("one whose code went unused past its minute is over"), Signing(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
