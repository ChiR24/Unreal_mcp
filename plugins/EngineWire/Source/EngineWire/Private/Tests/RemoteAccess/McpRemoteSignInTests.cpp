// McpRemoteSignInTests.cpp — the remote-access authorization server's sign-in, as an app goes through it: a sign-in
// approved with the owner's choice, its one-time code exchanged with PKCE S256 for tokens bound to the editor's
// address, the access token standing for a remote principal with that choice, and refresh tokens rotating (a spent
// one coming back ends the sign-in). Each case names its own client id and signs its grants out at the end, so apps
// the owner signed in are untouched.

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

namespace McpRemoteSignInTest
{
// RFC 7636 Appendix B: this verifier's S256 challenge is that string, so the store's hash is checked against the RFC.
const TCHAR* const RfcVerifier = TEXT("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
const TCHAR* const RfcChallenge = TEXT("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
const TCHAR* const Redirect = TEXT("https://app.example.test/callback");

FString NewClientId()
{
	return FString::Printf(TEXT("https://app.example.test/%s/client.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

FMcpRemoteChoice ReadWriteIn(const TCHAR* Folder)
{
	FMcpRemoteChoice Choice;
	Choice.Scopes = { TEXT("read"), TEXT("write") };
	Choice.Paths = { Folder };
	return Choice;
}

// A sign-in approved with Choice; its authorization code, or empty when the store refused a step.
FString ApprovedCode(const FString& ClientId, const FString& Resource, const FMcpRemoteChoice& Choice)
{
	FMcpRemotePending Pending;
	Pending.ClientId = ClientId;
	Pending.ClientName = TEXT("Sign-in test app");
	Pending.RedirectUri = Redirect;
	Pending.State = TEXT("state-1");
	Pending.CodeChallenge = RfcChallenge;
	Pending.Resource = Resource;
	const FString Id = McpRemoteStore::AddPending(Pending);
	FMcpRemotePending Approved;
	if (Id.IsEmpty() || !McpRemoteStore::Approve(Id, TEXT("test"), Choice) || !McpRemoteStore::GetPending(Id, Approved))
	{
		return FString();
	}
	return Approved.Code;
}

// A sign-in made the way an app makes one; false when a step was refused.
bool SignedInAt(const FString& ClientId, const FString& Resource, FMcpRemoteTokens& Out)
{
	FString Error;
	return McpRemoteStore::RedeemCode(ApprovedCode(ClientId, Resource, ReadWriteIn(TEXT("/Game/RefreshTest"))), ClientId,
		Redirect, RfcVerifier, Resource, Out, Error);
}

bool HasGrantFor(const FString& ClientId)
{
	return McpRemoteStore::ListGrants().ContainsByPredicate([&ClientId](const FMcpRemoteGrant& Grant) { return Grant.ClientId == ClientId; });
}

void SignOutClient(const FString& ClientId)
{
	for (const FMcpRemoteGrant& Grant : McpRemoteStore::ListGrants())
	{
		if (Grant.ClientId == ClientId)
		{
			McpRemoteStore::RevokeGrant(Grant.Id);
		}
	}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInCodeTest,
	"EngineWire.RemoteAccess.SignIn.Code",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInCodeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const FString Client = NewClientId();
	const FString Resource = TEXT("https://editor.example.test/mcp");
	FMcpRemoteTokens Tokens;
	FString Error;

	FMcpRemotePending Unapproved;
	Unapproved.ClientId = Client;
	Unapproved.CodeChallenge = RfcChallenge;
	const FString UnapprovedId = McpRemoteStore::AddPending(Unapproved);
	TestFalse(TEXT("an approval with no scope is refused"), McpRemoteStore::Approve(UnapprovedId, TEXT("test"), FMcpRemoteChoice()));

	// A wrong verifier spends the code: the right one cannot follow it.
	const FString Spent = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a sign-in was approved"), Spent.IsEmpty());
	TestFalse(TEXT("a wrong PKCE verifier is refused"), McpRemoteStore::RedeemCode(Spent, Client, Redirect,
		TEXT("wrong-verifier-wrong-verifier-wrong-verifier-0"), Resource, Tokens, Error));
	TestTrue(TEXT("as a PKCE mismatch"), Error.Contains(TEXT("PKCE")));
	TestFalse(TEXT("the code is spent by that try"), McpRemoteStore::RedeemCode(Spent, Client, Redirect, RfcVerifier, Resource, Tokens, Error));

	const FString OtherClient = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a code another client presents is refused"),
		McpRemoteStore::RedeemCode(OtherClient, NewClientId(), Redirect, RfcVerifier, Resource, Tokens, Error));
	const FString OtherResource = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a code asked for another address is refused"), McpRemoteStore::RedeemCode(OtherResource, Client, Redirect,
		RfcVerifier, TEXT("https://other.example.test/mcp"), Tokens, Error));
	TestTrue(TEXT("as a resource mismatch"), Error.Contains(TEXT("resource")));
	const FString CaseOnly = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a client id that differs only in case is another client"),
		McpRemoteStore::RedeemCode(CaseOnly, Client.ToUpper(), Redirect, RfcVerifier, Resource, Tokens, Error));
	TestFalse(TEXT("no refused exchange made a grant"), HasGrantFor(Client));

	const FString Code = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	if (!TestTrue(TEXT("the RFC 7636 verifier opens its S256 challenge"),
		McpRemoteStore::RedeemCode(Code, Client, Redirect, RfcVerifier, Resource, Tokens, Error)))
	{
		AddError(Error);
		SignOutClient(Client);
		return false;
	}
	TestTrue(TEXT("an access token"), Tokens.AccessToken.StartsWith(TEXT("ewa_")));
	TestTrue(TEXT("and a refresh token"), Tokens.RefreshToken.StartsWith(TEXT("ewr_")));
	TestEqual(TEXT("for the approved scopes"), Tokens.Scope, FString(TEXT("read write")));

	const FMcpCapabilityPrincipal App = McpRemoteStore::ResolveAccess(Tokens.AccessToken, Resource);
	TestTrue(TEXT("the token stands for a signed-in app"), App.bAuthenticated);
	TestTrue(TEXT("from outside"), App.bRemote);
	TestTrue(TEXT("that may read"), App.Scopes.Contains(EMcpCapabilityScope::Read));
	TestTrue(TEXT("and write"), App.Scopes.Contains(EMcpCapabilityScope::Write));
	TestFalse(TEXT("never admin"), App.Scopes.Contains(EMcpCapabilityScope::Admin));
	TestFalse(TEXT("and nothing not approved"), App.Scopes.Contains(EMcpCapabilityScope::Destructive));
	TestTrue(TEXT("in the approved folder only"), App.AllowedPathPrefixes == TArray<FString>{ TEXT("/Game/SignInTest") });
	TestFalse(TEXT("the token is no good at another address"),
		McpRemoteStore::ResolveAccess(Tokens.AccessToken, TEXT("https://other.example.test/mcp")).bAuthenticated);
	TestFalse(TEXT("a made-up token stands for no one"), McpRemoteStore::ResolveAccess(TEXT("ewa_madeup"), Resource).bAuthenticated);

	// RFC 9700 4.2.1: a code that comes back means someone else holds it; the sign-in it made ends.
	TestFalse(TEXT("the code works once"), McpRemoteStore::RedeemCode(Code, Client, Redirect, RfcVerifier, Resource, Tokens, Error));
	TestTrue(TEXT("its second use is named"), Error.Contains(TEXT("already used")));
	TestFalse(TEXT("and signs that app out"), McpRemoteStore::ResolveAccess(Tokens.AccessToken, Resource).bAuthenticated);
	TestFalse(TEXT("its grant is gone"), HasGrantFor(Client));
	SignOutClient(Client);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInRefreshTest,
	"EngineWire.RemoteAccess.SignIn.Refresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInRefreshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const FString Client = NewClientId();
	FMcpRemoteTokens First;
	FMcpRemoteTokens Next;
	FString Error;

	// A sign-in bound to an address this editor does not have ends on its first refresh (the store removes the grant
	// while that grant's own id names it).
	if (!TestTrue(TEXT("an app signs in"), SignedInAt(Client, TEXT("https://elsewhere.example.test/mcp"), First)))
	{
		return false;
	}
	TestFalse(TEXT("another client cannot use its refresh token"),
		McpRemoteStore::Refresh(First.RefreshToken, NewClientId(), FString(), {}, Next, Error));
	TestTrue(TEXT("and trying leaves the sign-in alone"), HasGrantFor(Client));
	TestFalse(TEXT("a sign-in made at another address does not refresh"),
		McpRemoteStore::Refresh(First.RefreshToken, Client, FString(), {}, Next, Error));
	TestTrue(TEXT("the app is told to sign in again"), Error.Contains(TEXT("sign in again")));
	TestFalse(TEXT("and is signed out"), HasGrantFor(Client));

	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled)
	{
		AddInfo(TEXT("Remote access is off in this editor, so no sign-in can be at its address: rotation is checked where it is on."));
		return true;
	}
	const FString Resource = Config.ResourceUrl();
	if (!TestTrue(TEXT("an app signs in at this editor's address"), SignedInAt(Client, Resource, First)))
	{
		return false;
	}
	TestTrue(TEXT("its refresh token gives new tokens"), McpRemoteStore::Refresh(First.RefreshToken, Client, Resource, {}, Next, Error));
	TestTrue(TEXT("with a new refresh token"), !Next.RefreshToken.IsEmpty() && Next.RefreshToken != First.RefreshToken);
	TestTrue(TEXT("and an access token that works"), McpRemoteStore::ResolveAccess(Next.AccessToken, Resource).bAuthenticated);
	FMcpRemoteTokens Narrow;
	TestFalse(TEXT("a refresh cannot add a scope"),
		McpRemoteStore::Refresh(Next.RefreshToken, Client, Resource, { TEXT("destructive") }, Narrow, Error));
	TestTrue(TEXT("but may narrow them"), McpRemoteStore::Refresh(Next.RefreshToken, Client, Resource, { TEXT("read") }, Narrow, Error));
	TestTrue(TEXT("to reading only"), McpRemoteStore::ResolveAccess(Narrow.AccessToken, Resource).Scopes
		== TArray<EMcpCapabilityScope>{ EMcpCapabilityScope::Read });

	// RFC 9700 4.14.2: a rotated-out refresh token coming back means two holders, and one is not the app.
	FMcpRemoteTokens Reused;
	TestFalse(TEXT("a spent refresh token is refused"), McpRemoteStore::Refresh(First.RefreshToken, Client, Resource, {}, Reused, Error));
	TestTrue(TEXT("as reused"), Error.Contains(TEXT("already used")));
	TestFalse(TEXT("and the sign-in ends for both holders"), HasGrantFor(Client));
	TestFalse(TEXT("its newest refresh token with it"), McpRemoteStore::Refresh(Narrow.RefreshToken, Client, Resource, {}, Reused, Error));
	TestFalse(TEXT("and its access token"), McpRemoteStore::ResolveAccess(Narrow.AccessToken, Resource).bAuthenticated);
	SignOutClient(Client);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInLinkTest,
	"EngineWire.RemoteAccess.SignIn.Link",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInLinkTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	TestTrue(TEXT("a link that allows nothing is not made"), McpRemoteStore::CreateLink(FMcpRemoteChoice(), 600).IsEmpty());

	const FString Code = McpRemoteStore::CreateLink(ReadWriteIn(TEXT("/Game/LinkTest")), 600);
	if (!TestFalse(TEXT("a connect link is made"), Code.IsEmpty()))
	{
		return false;
	}
	TestTrue(TEXT("its code is long enough not to guess"), Code.Len() >= 32);
	TestTrue(TEXT("the sign-in page sees it"), McpRemoteStore::PeekLink(Code));
	TestTrue(TEXT("without spending it"), McpRemoteStore::PeekLink(Code));

	FMcpRemoteChoice Taken;
	TestTrue(TEXT("the first sign-in takes it"), McpRemoteStore::TakeLink(Code, Taken));
	TestTrue(TEXT("with the owner's scopes"), Taken.Scopes == ReadWriteIn(TEXT("/Game/LinkTest")).Scopes);
	TestTrue(TEXT("and folder"), Taken.Paths == TArray<FString>{ TEXT("/Game/LinkTest") });
	TestFalse(TEXT("then it works for no one else"), McpRemoteStore::TakeLink(Code, Taken));
	TestFalse(TEXT("and the page no longer sees it"), McpRemoteStore::PeekLink(Code));
	TestFalse(TEXT("a made-up code takes nothing"), McpRemoteStore::TakeLink(TEXT("not-a-link-code-not-a-link-code"), Taken));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInChoiceTest,
	"EngineWire.RemoteAccess.SignIn.Choice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TArray<EMcpCapabilityScope> Scopes = McpRemoteStore::ScopesOf(
		{ TEXT("read"), TEXT("admin"), TEXT("write"), TEXT("Admin"), TEXT("bogus"), TEXT("destructive"), TEXT("read") });
	TestTrue(TEXT("scope words become read, write and destructive, each once; admin and unknown words are dropped"), Scopes
		== TArray<EMcpCapabilityScope>{ EMcpCapabilityScope::Read, EMcpCapabilityScope::Write, EMcpCapabilityScope::Destructive });

	const TArray<FString> Paths = McpRemoteStore::CleanPaths(
		TEXT(" /Game/Levels/ , /Game//Twice, Game/NoSlash, /Game/Bad Name, /Game/../Engine, /, /Game/Ok_1-2,/Game/Levels"));
	TestTrue(TEXT("typed folders keep only clean /Root/... paths, once each, trailing slash off"), Paths
		== TArray<FString>{ TEXT("/Game/Levels"), TEXT("/Game/Ok_1-2") });
	TestEqual(TEXT("nothing typed is no folder limit"), McpRemoteStore::CleanPaths(TEXT("  ")).Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
