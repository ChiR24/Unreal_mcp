// McpRemoteSignInRulesTests.cpp — the rules a sign-in keeps on the way to tokens: its status only moves on from undecided,
// an approval holds only clean folders, the token request repeats the redirect_uri the authorization request named,
// nothing is handed out that the grants file does not hold, a token request naming another address is invalid_target
// and ends nothing, and a refresh token rotated out ends its sign-in whenever it comes back. Each case runs on a store
// of its own (McpRemoteStore::FTestScope).

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

namespace McpRemoteSignInRulesTest
{
FMcpRemotePending::EState StatusOf(const FString& Id)
{
	FMcpRemotePending Live;
	McpRemoteStore::GetPending(Id, Live);
	return Live.Status;
}

// The address a sign-in must be bound to for a refresh to go through; empty where remote access is off.
FString RefreshableResource(FAutomationTestBase& Test)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled)
	{
		Test.AddInfo(TEXT("Remote access is off in this editor, so no sign-in can be at its address: refreshes are checked where it is on."));
	}
	return Config.bEnabled ? Config.ResourceUrl() : FString();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignInStatusTest, "EngineWire.RemoteAccess.SignIn.Status",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInStatusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	using namespace McpRemoteSignInRulesTest;
	using EState = FMcpRemotePending::EState;
	const McpRemoteStore::FTestScope Isolated;
	const FString Resource = TEXT("https://editor.example.test/mcp");

	const FString Asked = OpenSignIn(NewClientId(), Resource);
	TestTrue(TEXT("a sign-in is put to the owner in the editor"), McpRemoteStore::AskOwner(Asked, ReadWriteIn(TEXT("/Game/A"))));
	TestTrue(TEXT("and waits"), StatusOf(Asked) == EState::Waiting);
	TestTrue(TEXT("the owner approves it there"), McpRemoteStore::Approve(Asked, TEXT("editor"), ReadWriteIn(TEXT("/Game/A"))));
	TestFalse(TEXT("a Deny after the approval changes nothing"), McpRemoteStore::Deny(Asked));
	TestFalse(TEXT("nor does a page that read it before, asking again"), McpRemoteStore::AskOwner(Asked, ReadWriteIn(TEXT("/Game/B"))));
	TestFalse(TEXT("nor a second approval"), McpRemoteStore::Approve(Asked, TEXT("token"), ReadWriteIn(TEXT("/Game/B"))));
	FMcpRemotePending Taken;
	TestTrue(TEXT("it stays approved"), McpRemoteStore::TakeCode(Asked, Taken) && Taken.Status == EState::Approved);
	TestTrue(TEXT("with the choice approved"), Taken.Choice.Paths == TArray<FString>{ TEXT("/Game/A") });
	TestTrue(TEXT("and its code for the app"), Taken.Code.StartsWith(TEXT("ewc_")));
	TestTrue(TEXT("handed out once"), McpRemoteStore::TakeCode(Asked, Taken) && Taken.Code.IsEmpty());

	const FString Denied = OpenSignIn(NewClientId(), Resource);
	TestTrue(TEXT("a sign-in is denied"), McpRemoteStore::Deny(Denied));
	TestFalse(TEXT("then no approval takes it"), McpRemoteStore::Approve(Denied, TEXT("editor"), ReadWriteIn(TEXT("/Game/A"))));
	TestFalse(TEXT("nor asking the owner again"), McpRemoteStore::AskOwner(Denied, ReadWriteIn(TEXT("/Game/A"))));
	TestTrue(TEXT("it stays denied"), StatusOf(Denied) == EState::Denied);
	TestFalse(TEXT("a sign-in that is gone takes nothing"), McpRemoteStore::Deny(TEXT("no-such-sign-in")));

	// An approval never holds a folder limit that is not clean: it would not be the limit the owner meant.
	const FString Open = OpenSignIn(NewClientId(), Resource);
	for (const TCHAR* Folder : { TEXT("/Game/Props/*"), TEXT("Game/NoSlash"), TEXT("/Game/A,/Game/B") })
	{
		TestFalse(FString::Printf(TEXT("an approval limited to '%s' is refused"), Folder),
			McpRemoteStore::Approve(Open, TEXT("editor"), ReadWriteIn(Folder)));
	}
	FMcpRemoteChoice Admin = ReadWriteIn(TEXT("/Game/A"));
	Admin.Scopes.Add(TEXT("admin"));
	TestFalse(TEXT("so is one with a scope beyond read, write and destructive"), McpRemoteStore::Approve(Open, TEXT("editor"), Admin));
	TestTrue(TEXT("and the sign-in is still undecided"), StatusOf(Open) == EState::Open);
	TestTrue(TEXT("for an approval it may hold"), McpRemoteStore::Approve(Open, TEXT("editor"), ReadWriteIn(TEXT("/Game/A"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignInRedirectTest, "EngineWire.RemoteAccess.SignIn.RedirectUri",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInRedirectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const McpRemoteStore::FTestScope Isolated;
	const FString Client = NewClientId();
	const FString Resource = TEXT("https://editor.example.test/mcp");
	const FMcpRemoteChoice Choice = ReadWriteIn(TEXT("/Game/RedirectTest"));
	FMcpRemoteTokens Tokens;
	FMcpRemoteTokenError Error;

	// RFC 6749 4.1.3: an authorization request that named redirect_uri needs it again, the same, in the token request.
	TestFalse(TEXT("a code asked for with redirect_uri is refused without it"), McpRemoteStore::RedeemCode(
		ApprovedCode(Client, Resource, Choice), Client, FString(), RfcVerifier, Resource, Tokens, Error));
	TestTrue(TEXT("as a request missing it"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidRequest);
	TestFalse(TEXT("and with another one"), McpRemoteStore::RedeemCode(ApprovedCode(Client, Resource, Choice), Client,
		TEXT("https://app.example.test/elsewhere"), RfcVerifier, Resource, Tokens, Error));
	TestTrue(TEXT("and is taken with the same one"), McpRemoteStore::RedeemCode(ApprovedCode(Client, Resource, Choice), Client,
		Redirect, RfcVerifier, Resource, Tokens, Error));
	// One the authorization request left out (the client's only registered URI stood in) may come or not.
	TestTrue(TEXT("a code asked for without redirect_uri is taken without it"), McpRemoteStore::RedeemCode(
		ApprovedCode(Client, Resource, Choice, false), Client, FString(), RfcVerifier, Resource, Tokens, Error));
	TestTrue(TEXT("or with that URI"), McpRemoteStore::RedeemCode(ApprovedCode(Client, Resource, Choice, false), Client,
		Redirect, RfcVerifier, Resource, Tokens, Error));
	TestFalse(TEXT("but not with another"), McpRemoteStore::RedeemCode(ApprovedCode(Client, Resource, Choice, false), Client,
		TEXT("https://app.example.test/elsewhere"), RfcVerifier, Resource, Tokens, Error));
	// RFC 8707 2.2: a token request naming another address than the code was made for (a trailing slash) is invalid_target.
	const FString Slashed = ApprovedCode(Client, Resource, Choice);
	TestFalse(TEXT("a code taken for another resource is refused"), McpRemoteStore::RedeemCode(Slashed, Client, Redirect,
		RfcVerifier, Resource + TEXT("/"), Tokens, Error));
	TestTrue(TEXT("as invalid_target"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidTarget);
	TestTrue(TEXT("and the app exchanges the same code once it names the address right"), McpRemoteStore::RedeemCode(Slashed,
		Client, Redirect, RfcVerifier, Resource, Tokens, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignInLifetimeTest, "EngineWire.RemoteAccess.SignIn.Lifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInLifetimeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A 10-minute link made at editor clock 0 and wall clock 400 (codes and access tokens end the same way).
	const McpRemoteStoreDetail::FDeadline Link{ 600.0, 1000 };
	TestFalse(TEXT("halfway through its life it is live"), Link.PassedAt(300.0, 700));
	TestTrue(TEXT("after the machine slept 8 hours (the editor's clock stood still) it has ended"), Link.PassedAt(300.0, 700 + 28800));
	TestTrue(TEXT("with the wall clock set back a day, it still ends on the editor's clock"), Link.PassedAt(700.0, 700 - 86400));
	TestFalse(TEXT("a used code kept 10 minutes past its life to catch a replay is kept"), Link.PassedAt(900.0, 1300, 600.0));
	TestTrue(TEXT("and then goes"), Link.PassedAt(1300.0, 1700, 600.0));
	const McpRemoteStoreDetail::FDeadline Fresh = McpRemoteStoreDetail::FDeadline::In(600.0);
	TestFalse(TEXT("one made now is live"), Fresh.Passed());
	TestTrue(TEXT("on both clocks"), Fresh.Wall >= McpRemoteStoreDetail::UnixNow() + 599 && Fresh.Mono > FPlatformTime::Seconds() + 599.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignInSavingTest, "EngineWire.RemoteAccess.SignIn.Saving",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInSavingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const McpRemoteStore::FTestScope Isolated;
	McpRemoteStore::FTestStore& Store = Isolated.GetStore();
	const FString Resource = McpRemoteSignInRulesTest::RefreshableResource(*this);
	const FString Client = NewClientId();
	FMcpRemoteTokens First;
	FMcpRemoteTokenError Error;

	// A sign-in the grants file cannot take hands out nothing, and its code can be exchanged again once it can.
	const FString Code = ApprovedCode(Client, Resource.IsEmpty() ? TEXT("https://editor.example.test/mcp") : *Resource,
		ReadWriteIn(TEXT("/Game/SavingTest")));
	Store.BlockSaving(true);
	TestFalse(TEXT("an exchange the grants file cannot take is refused"), McpRemoteStore::RedeemCode(Code, Client, Redirect,
		RfcVerifier, FString(), First, Error));
	TestTrue(TEXT("as the editor's own failure, to try again"), Error.Kind == FMcpRemoteTokenError::EKind::Unavailable);
	TestTrue(TEXT("with no token handed out"), First.AccessToken.IsEmpty() && First.RefreshToken.IsEmpty());
	TestFalse(TEXT("and no grant made"), HasGrantFor(Client));
	Store.BlockSaving(false);
	if (!TestTrue(TEXT("the same code is taken once it can be saved"), McpRemoteStore::RedeemCode(Code, Client, Redirect,
		RfcVerifier, FString(), First, Error)))
	{
		return false;
	}
	Store.Restart();
	TestTrue(TEXT("the grant is in the file a restart reads"), HasGrantFor(Client));

	if (!Resource.IsEmpty())
	{
		// RFC 8707 2.2: a renewal naming the address another way (a trailing slash) is invalid_target; the sign-in stays.
		FMcpRemoteTokens Next;
		TestFalse(TEXT("a refresh for another resource is refused"), McpRemoteStore::Refresh(First.RefreshToken, Client,
			Resource + TEXT("/"), {}, Next, Error));
		TestTrue(TEXT("as invalid_target"), Error.Kind == FMcpRemoteTokenError::EKind::InvalidTarget && Next.RefreshToken.IsEmpty());
		// A renewal the grants file cannot take keeps the refresh token the app has.
		Store.BlockSaving(true);
		TestFalse(TEXT("a refresh the grants file cannot take is refused"), McpRemoteStore::Refresh(First.RefreshToken, Client,
			Resource, {}, Next, Error));
		TestTrue(TEXT("to try again"), Error.Kind == FMcpRemoteTokenError::EKind::Unavailable && Next.RefreshToken.IsEmpty());
		Store.BlockSaving(false);
		TestTrue(TEXT("the same refresh token then renews"), McpRemoteStore::Refresh(First.RefreshToken, Client, Resource, {}, Next, Error));
		Store.Restart();
		TestTrue(TEXT("and the new one still does after a restart"), McpRemoteStore::Refresh(Next.RefreshToken, Client, Resource, {},
			First, Error));
	}

	// A sign-out holds across a restart even when the grants file cannot be written: the file goes instead.
	const TArray<FMcpRemoteGrant> Grants = McpRemoteStore::ListGrants();
	if (!TestEqual(TEXT("one app is signed in"), Grants.Num(), 1))
	{
		return false;
	}
	Store.BlockSaving(true);
	bool bSaved = false;
	TestTrue(TEXT("the app is signed out"), McpRemoteStore::RevokeGrant(Grants[0].Id, &bSaved));
	TestTrue(TEXT("for good, although the file could not be written"), bSaved);
	TestFalse(TEXT("the file that named it is gone"), IFileManager::Get().FileExists(*Store.GrantsFile()));
	Store.BlockSaving(false);
	Store.Restart();
	TestFalse(TEXT("so a restart does not bring it back"), HasGrantFor(Client));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteSignInReplayTest, "EngineWire.RemoteAccess.SignIn.Replay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInReplayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	const McpRemoteStore::FTestScope Isolated;
	McpRemoteStore::FTestStore& Store = Isolated.GetStore();
	const FString Resource = McpRemoteSignInRulesTest::RefreshableResource(*this);
	const FString Client = NewClientId();
	FMcpRemoteTokens First;
	FMcpRemoteTokens Latest;
	FMcpRemoteTokenError Error;
	if (Resource.IsEmpty())
	{
		return true;
	}
	if (!TestTrue(TEXT("an app signs in"), SignedInAt(Client, Resource, First)))
	{
		return false;
	}
	// RFC 9700 4.14.2 for the sign-in's whole life: far more renewals than any list of old tokens would keep.
	Latest = First;
	for (int32 Renewal = 0; Renewal < 40; ++Renewal)
	{
		FMcpRemoteTokens Next;
		if (!TestTrue(TEXT("each refresh renews"), McpRemoteStore::Refresh(Latest.RefreshToken, Client, Resource, {}, Next, Error)))
		{
			return false;
		}
		Latest = Next;
	}
	Store.Restart();
	FMcpRemoteTokens Reused;
	TestFalse(TEXT("the first refresh token, 40 renewals and a restart ago, is refused"),
		McpRemoteStore::Refresh(First.RefreshToken, Client, Resource, {}, Reused, Error));
	TestTrue(TEXT("as reused"), Error.Text.Contains(TEXT("already used")));
	TestFalse(TEXT("and ends the sign-in"), HasGrantFor(Client));
	TestFalse(TEXT("its newest refresh token with it"), McpRemoteStore::Refresh(Latest.RefreshToken, Client, Resource, {}, Reused, Error));

	// A grant saved before refresh tokens were signed still loads and renews; its token, rotated out, ends it.
	const FString LegacyToken = TEXT("ewr_") + McpRemoteCrypto::NewSecret(TEXT(""));
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	const FString Saved = FString::Printf(TEXT("{\"version\":1,\"grants\":[{\"id\":\"g_legacytestgrant\",\"clientId\":\"%s\",")
		TEXT("\"clientName\":\"Earlier app\",\"resource\":\"%s\",\"scopes\":[\"read\"],\"paths\":[],\"approvedBy\":\"link\",")
		TEXT("\"createdAt\":%lld,\"lastUsedAt\":%lld,\"refreshHash\":\"%s\",\"spentRefreshHashes\":[]}]}"), *Client, *Resource, Now, Now,
		*McpRemoteCrypto::HashOf(LegacyToken));
	TestTrue(TEXT("an earlier grants file is written"), FFileHelper::SaveStringToFile(Saved, *Store.GrantsFile()));
	Store.Restart();
	TestTrue(TEXT("its grant loads"), HasGrantFor(Client));
	FMcpRemoteTokens Renewed;
	TestTrue(TEXT("and its refresh token renews"), McpRemoteStore::Refresh(LegacyToken, Client, Resource, {}, Renewed, Error));
	TestTrue(TEXT("into one that names its sign-in"), Renewed.RefreshToken.StartsWith(TEXT("ewr_g_legacytestgrant.")));
	TestTrue(TEXT("which renews too"), McpRemoteStore::Refresh(Renewed.RefreshToken, Client, Resource, {}, Latest, Error));
	TestFalse(TEXT("the earlier token coming back is refused"), McpRemoteStore::Refresh(LegacyToken, Client, Resource, {}, Reused, Error));
	TestFalse(TEXT("and ends that sign-in"), HasGrantFor(Client));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteDigestTest, "EngineWire.RemoteAccess.SignIn.Digests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteDigestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString Digest;
	TestTrue(TEXT("SHA-256 is made"), McpRemoteCrypto::TryHashOf(McpRemoteSignInTest::RfcVerifier, Digest));
	TestEqual(TEXT("as RFC 7636 Appendix B gives it"), Digest, FString(McpRemoteSignInTest::RfcChallenge));
	TestTrue(TEXT("HMAC-SHA-256 is made"), McpRemoteCrypto::TryMacOf(TEXT("Jefe"), TEXT("what do ya want for nothing?"), Digest));
	TestEqual(TEXT("as RFC 4231 test case 2 gives it"), Digest, FString(TEXT("W9zBRr9gdU5qBCQmCJV1x1oAPwidJzmDnexYuWTsOEM")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
