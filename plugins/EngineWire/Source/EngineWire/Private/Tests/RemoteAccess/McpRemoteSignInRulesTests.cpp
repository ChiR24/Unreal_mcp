// McpRemoteSignInRulesTests.cpp — the rules a sign-in keeps on the way to tokens: its status only moves on from undecided,
// an approval holds only clean folders, and the token request repeats the redirect_uri the authorization request named.
// Each case runs on a store of its own (McpRemoteStore::FTestScope).

#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace McpRemoteSignInRulesTest
{
FMcpRemotePending::EState StatusOf(const FString& Id)
{
	FMcpRemotePending Live;
	McpRemoteStore::GetPending(Id, Live);
	return Live.Status;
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
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
