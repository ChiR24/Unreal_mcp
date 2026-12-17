// McpRemoteSignInTests.cpp — the remote-access authorization server's sign-in, as an app goes through it: a sign-in
// approved with the owner's choice, its one-time code exchanged with PKCE S256 for tokens bound to the editor's
// address, the access token standing for a remote principal with that choice, refresh tokens rotating (a spent
// one coming back ends the sign-in), and the room sign-ins in progress share. Each case runs on a store of its own
// (McpRemoteStore::FTestScope), so the apps and links the owner has are never seen, evicted or signed out.

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInCodeTest,
	"EngineWire.RemoteAccess.SignIn.Code",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInCodeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const McpRemoteStore::FTestScope Isolated;
	const FString Client = NewClientId();
	const FString Resource = TEXT("https://editor.example.test/mcp");
	FMcpRemoteTokens Tokens;
	FMcpRemoteTokenError Error;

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
	TestTrue(TEXT("as a PKCE mismatch"), Error.Text.Contains(TEXT("PKCE")));
	TestTrue(TEXT("named invalid_grant"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidGrant);
	TestFalse(TEXT("the code is spent by that try"), McpRemoteStore::RedeemCode(Spent, Client, Redirect, RfcVerifier, Resource, Tokens, Error));

	const FString OtherClient = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a code another client presents is refused"),
		McpRemoteStore::RedeemCode(OtherClient, NewClientId(), Redirect, RfcVerifier, Resource, Tokens, Error));
	const FString OtherResource = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a code asked for another address is refused"), McpRemoteStore::RedeemCode(OtherResource, Client, Redirect,
		RfcVerifier, TEXT("https://other.example.test/mcp"), Tokens, Error));
	TestTrue(TEXT("as a resource mismatch"), Error.Text.Contains(TEXT("resource")));
	const FString CaseOnly = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	TestFalse(TEXT("a client id that differs only in case is another client"),
		McpRemoteStore::RedeemCode(CaseOnly, Client.ToUpper(), Redirect, RfcVerifier, Resource, Tokens, Error));
	TestFalse(TEXT("no refused exchange made a grant"), HasGrantFor(Client));

	const FString Code = ApprovedCode(Client, Resource, ReadWriteIn(TEXT("/Game/SignInTest")));
	if (!TestTrue(TEXT("the RFC 7636 verifier opens its S256 challenge"),
		McpRemoteStore::RedeemCode(Code, Client, Redirect, RfcVerifier, Resource, Tokens, Error)))
	{
		AddError(Error.Text);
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
	TestTrue(TEXT("its second use is named"), Error.Text.Contains(TEXT("already used")));
	TestFalse(TEXT("and signs that app out"), McpRemoteStore::ResolveAccess(Tokens.AccessToken, Resource).bAuthenticated);
	TestFalse(TEXT("its grant is gone"), HasGrantFor(Client));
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
	const McpRemoteStore::FTestScope Isolated;
	const FString Client = NewClientId();
	FMcpRemoteTokens First;
	FMcpRemoteTokens Next;
	FMcpRemoteTokenError Error;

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
	TestTrue(TEXT("the app is told to sign in again"), Error.Text.Contains(TEXT("sign in again")));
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
	TestTrue(TEXT("which is invalid_scope, whatever its text"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidScope);
	TestTrue(TEXT("but may narrow them"), McpRemoteStore::Refresh(Next.RefreshToken, Client, Resource, { TEXT("read") }, Narrow, Error));
	TestTrue(TEXT("to reading only"), McpRemoteStore::ResolveAccess(Narrow.AccessToken, Resource).Scopes
		== TArray<EMcpCapabilityScope>{ EMcpCapabilityScope::Read });

	// RFC 9700 4.14.2: a rotated-out refresh token coming back means two holders, and one is not the app.
	FMcpRemoteTokens Reused;
	TestFalse(TEXT("a spent refresh token is refused"), McpRemoteStore::Refresh(First.RefreshToken, Client, Resource, {}, Reused, Error));
	TestTrue(TEXT("as reused"), Error.Text.Contains(TEXT("already used")));
	TestTrue(TEXT("named invalid_grant"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidGrant);
	TestFalse(TEXT("and the sign-in ends for both holders"), HasGrantFor(Client));
	TestFalse(TEXT("its newest refresh token with it"), McpRemoteStore::Refresh(Narrow.RefreshToken, Client, Resource, {}, Reused, Error));
	TestFalse(TEXT("and its access token"), McpRemoteStore::ResolveAccess(Narrow.AccessToken, Resource).bAuthenticated);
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
	const McpRemoteStore::FTestScope Isolated;
	TestTrue(TEXT("a link that allows nothing is not made"), McpRemoteStore::CreateLink(FMcpRemoteChoice(), 600).IsEmpty());
	TestTrue(TEXT("nor one limited to a folder that is not one"), McpRemoteStore::CreateLink(ReadWriteIn(TEXT("Game/NoSlash")), 600).IsEmpty());

	const FString Code = McpRemoteStore::CreateLink(ReadWriteIn(TEXT("/Game/LinkTest")), 600);
	if (!TestFalse(TEXT("a connect link is made"), Code.IsEmpty()))
	{
		return false;
	}
	TestTrue(TEXT("its code is long enough not to guess"), Code.Len() >= 32);
	TestTrue(TEXT("the sign-in page sees it"), McpRemoteStore::PeekLink(Code));
	FMcpRemoteChoice Peeked;
	TestTrue(TEXT("without spending it, and reads what it allows"), McpRemoteStore::PeekLink(Code, &Peeked)
		&& Peeked.Paths == TArray<FString>{ TEXT("/Game/LinkTest") } && McpRemoteStore::PeekLink(Code));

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
	TestEqual(TEXT("the owner reads a choice in the words of the panel's tick boxes"), McpRemoteStore::InWords(
		{ { TEXT("destructive"), TEXT("write"), TEXT("read") }, { TEXT("/Game/Levels") } }),
		FString(TEXT("look and make changes and delete things, only in /Game/Levels")));

	TArray<FString> Paths;
	FString Problem;
	TestTrue(TEXT("typed folders are taken as clean /Root/... paths, once each, trailing slash off"), McpRemoteStore::ParsePaths(
		TEXT(" /Game/Levels/ , /Game/Ok_1-2,/Game/Levels, "), Paths, Problem));
	TestTrue(TEXT("in the order typed"), Paths == TArray<FString>{ TEXT("/Game/Levels"), TEXT("/Game/Ok_1-2") });
	TestTrue(TEXT("nothing typed is no folder limit"), McpRemoteStore::ParsePaths(TEXT("  "), Paths, Problem) && Paths.Num() == 0);
	// A folder limit the owner typed is refused whole, never dropped: dropping the last one would leave the whole project.
	for (const TCHAR* Typed : { TEXT("/Game/Props/*"), TEXT("Game/NoSlash"), TEXT("/Game/Ok, /Game//Twice"), TEXT("/Game/Bad Name"),
		TEXT("/Game/../Engine"), TEXT("/") })
	{
		TestFalse(FString::Printf(TEXT("'%s' is refused"), Typed), McpRemoteStore::ParsePaths(Typed, Paths, Problem));
		TestEqual(FString::Printf(TEXT("'%s' leaves no folder taken"), Typed), Paths.Num(), 0);
		TestEqual(FString::Printf(TEXT("'%s' gives CleanPaths no folder either"), Typed), McpRemoteStore::CleanPaths(Typed).Num(), 0);
	}
	TestTrue(TEXT("and the reason names it"), McpRemoteStore::ParsePaths(TEXT("/Game/A, Game/B"), Paths, Problem) == false
		&& Problem.Contains(TEXT("'Game/B'")));
	FString Seventeen;
	for (int32 Index = 0; Index < 17; ++Index)
	{
		Seventeen += FString::Printf(TEXT("/Game/F%d,"), Index);
	}
	TestFalse(TEXT("more than 16 folders are refused, not cut to 16"), McpRemoteStore::ParsePaths(Seventeen, Paths, Problem));
	return true;
}

namespace McpRemoteSignInRoomTest
{
bool IsLive(const FString& Id)
{
	FMcpRemotePending Live;
	return !Id.IsEmpty() && McpRemoteStore::GetPending(Id, Live);
}

int32 LiveOf(const TArray<FString>& Ids)
{
	return Ids.FilterByPredicate([](const FString& Id) { return IsLive(Id); }).Num();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInRoomTest,
	"EngineWire.RemoteAccess.SignIn.Room",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInRoomTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	using namespace McpRemoteSignInRoomTest;
	const McpRemoteStore::FTestScope Isolated;
	const FString Resource = TEXT("https://editor.example.test/mcp");
	const FString Known = NewClientId();
	FMcpRemoteTokens Tokens;
	TestTrue(TEXT("an app signs in"), SignedInAt(Known, Resource, Tokens));

	// Anyone can start sign-ins for any app: one app's many never end another app's.
	const FString Owner = OpenSignIn(NewClientId(), Resource);
	const FString Stranger = NewClientId();
	TArray<FString> Flood;
	for (int32 Index = 0; Index < 40; ++Index)
	{
		Flood.Add(OpenSignIn(Stranger, Resource));
	}
	TestTrue(TEXT("one app's 40 sign-ins leave another app's sign-in in progress"), IsLive(Owner));
	TestEqual(TEXT("that app keeps 4"), LiveOf(Flood), 4);
	TestTrue(TEXT("its newest"), IsLive(Flood.Last()) && !IsLive(Flood[35]));

	TArray<FString> Singles;
	for (int32 Index = 0; Index < 27; ++Index)
	{
		Singles.Add(OpenSignIn(NewClientId(), Resource));
	}
	TestEqual(TEXT("27 more apps each get room, 32 in all"), LiveOf(Singles), 27);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestFalse(TEXT("then a new app takes the place of a sign-in of the app holding the most"),
			OpenSignIn(NewClientId(), Resource).IsEmpty());
	}
	TestEqual(TEXT("its oldest, while it keeps one"), LiveOf(Flood), 1);
	bool bBusy = false;
	FMcpRemotePending Late;
	Late.ClientId = NewClientId();
	TestTrue(TEXT("once every app holds one, a new app is refused for now"), McpRemoteStore::AddPending(Late, &bBusy).IsEmpty()
		&& bBusy);
	TestTrue(TEXT("and every sign-in in progress stays"), IsLive(Owner) && LiveOf(Singles) == 27 && LiveOf(Flood) == 1);
	TestTrue(TEXT("an app holding one may start again: its own oldest makes room"), !OpenSignIn(Stranger, Resource).IsEmpty()
		&& LiveOf(Flood) == 0);

	TestFalse(TEXT("an app signed in now has room however full the rest is"), OpenSignIn(Known, Resource).IsEmpty());
	TArray<FString> KnownMore;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		KnownMore.Add(OpenSignIn(Known, Resource));
	}
	TestEqual(TEXT("and holds 4 at most too"), LiveOf(KnownMore), 4);
	TestTrue(TEXT("still leaving the others"), IsLive(Owner) && LiveOf(Singles) == 27);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
