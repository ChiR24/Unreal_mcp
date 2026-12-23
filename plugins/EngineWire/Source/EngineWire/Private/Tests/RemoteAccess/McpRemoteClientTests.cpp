// McpRemoteClientTests.cpp — how the authorization server treats the apps that sign in: the name an app gives is shown
// and logged as one line, a client with a secret authenticates only the way it registered, a signed assertion is
// taken once, with room kept per client, fetches of unknown apps' documents leave room for signed-in apps, and an app's
// last document outlasts a failed fetch for a while. Every case builds its own values and never reaches the editor's
// grants, clients or files.

#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClientLimits.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"

#include <limits>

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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteAssertionLedgerTest,
	"EngineWire.RemoteAccess.Clients.AssertionReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteAssertionLedgerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<double> NoNbf;
	const int64 T = 1800000000;
	FString Error;
	{
		FMcpRemoteAssertionLedger Ledger;
		const double Exp = static_cast<double>(T + 300);
		TestTrue(TEXT("a fresh assertion is taken"), Ledger.Take(TEXT("https://a.example/c"), TEXT("j1"), Exp, NoNbf, T, Error));
		TestFalse(TEXT("the same one again is refused"), Ledger.Take(TEXT("https://a.example/c"), TEXT("j1"), Exp, NoNbf, T + 1, Error));
		TestTrue(TEXT("as already used"), Error.Contains(TEXT("already used")));
		TestTrue(TEXT("another client's jti of the same text is its own"),
			Ledger.Take(TEXT("https://b.example/c"), TEXT("j1"), Exp, NoNbf, T + 1, Error));
		TestFalse(TEXT("refused at the last second its time check passes"),
			Ledger.Take(TEXT("https://a.example/c"), TEXT("j1"), Exp, NoNbf, T + 330, Error));
		TestTrue(TEXT("still as already used: its marker is live"), Error.Contains(TEXT("already used")));
		TestFalse(TEXT("a second later the time check refuses it"),
			Ledger.Take(TEXT("https://a.example/c"), TEXT("j1"), Exp, NoNbf, T + 331, Error));
		TestTrue(TEXT("as expired"), Error.Contains(TEXT("expired")));
		TestTrue(TEXT("another assertion then"), Ledger.Take(TEXT("https://c.example/c"), TEXT("j9"), static_cast<double>(T + 1000),
			NoNbf, T + 331, Error));
		TestEqual(TEXT("sweeps the markers whose assertions can no longer pass"), Ledger.Num(), 1);
		TestFalse(TEXT("a wall clock set back does not bring the swept one back"),
			Ledger.Take(TEXT("https://a.example/c"), TEXT("j1"), Exp, NoNbf, T + 10, Error));
		TestTrue(TEXT("as expired, not as new"), Error.Contains(TEXT("expired")));
	}
	{
		FMcpRemoteAssertionLedger Ledger;
		TestFalse(TEXT("an assertion valid for over 15 minutes is refused"),
			Ledger.Take(TEXT("c"), TEXT("j"), static_cast<double>(T + 901), NoNbf, T, Error));
		TestFalse(TEXT("one not valid yet is refused"),
			Ledger.Take(TEXT("c"), TEXT("j"), static_cast<double>(T + 300), TOptional<double>(static_cast<double>(T + 31)), T, Error));
		TestFalse(TEXT("an exp that is not a number is refused"),
			Ledger.Take(TEXT("c"), TEXT("j"), std::numeric_limits<double>::quiet_NaN(), NoNbf, T, Error));
		TestEqual(TEXT("and none of them left a marker"), Ledger.Num(), 0);
	}
	{
		FMcpRemoteAssertionLedger::FLimits Limits;
		Limits.PerClient = 3;
		Limits.Shared = 4;
		Limits.Floor = 1;
		Limits.Ceiling = 6;
		FMcpRemoteAssertionLedger Ledger(Limits);
		const double Exp = static_cast<double>(T + 600);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TestTrue(TEXT("a client takes up to its own room"), Ledger.Take(TEXT("busy"), FString::FromInt(Index), Exp, NoNbf, T, Error));
		}
		TestFalse(TEXT("past its room it is refused"), Ledger.Take(TEXT("busy"), TEXT("3"), Exp, NoNbf, T, Error));
		TestTrue(TEXT("as this client's"), Error.Contains(TEXT("this client")));
		TestFalse(TEXT("its markers were not dropped to make room"), Ledger.Take(TEXT("busy"), TEXT("0"), Exp, NoNbf, T, Error));
		TestTrue(TEXT("another client still signs in"), Ledger.Take(TEXT("quiet"), TEXT("0"), Exp, NoNbf, T, Error));
		TestTrue(TEXT("past the shared size, a client holding none is still taken"),
			Ledger.Take(TEXT("third"), TEXT("0"), Exp, NoNbf, T, Error));
		TestFalse(TEXT("but one already holding its floor waits"), Ledger.Take(TEXT("quiet"), TEXT("1"), Exp, NoNbf, T, Error));
		TestTrue(TEXT("a fourth client is taken up to the ceiling"), Ledger.Take(TEXT("fourth"), TEXT("0"), Exp, NoNbf, T, Error));
		TestFalse(TEXT("and nobody past it"), Ledger.Take(TEXT("fifth"), TEXT("0"), Exp, NoNbf, T, Error));
		TestEqual(TEXT("every live marker is kept"), Ledger.Num(), 6);
		TestTrue(TEXT("room comes back as markers expire"), Ledger.Take(TEXT("busy"), TEXT("3"), Exp + 700.0, NoNbf, T + 631, Error));
		TestEqual(TEXT("only the expired ones went"), Ledger.Num(), 1);
	}
	return true;
}

namespace McpRemoteClientTest
{
// How many fetches a fresh default budget gives within one moment.
int32 FetchesInOneMinute(bool bSignedIn)
{
	FMcpRemoteFetchBudget Budget;
	int32 Taken = 0;
	while (Taken < 100 && Budget.Take(bSignedIn, 0.0))
	{
		++Taken;
	}
	return Taken;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteFetchBudgetTest,
	"EngineWire.RemoteAccess.Clients.FetchBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteFetchBudgetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("the default budget is 30 a minute"), McpRemoteClientTest::FetchesInOneMinute(true), 30);
	TestEqual(TEXT("of which unknown apps take 20"), McpRemoteClientTest::FetchesInOneMinute(false), 20);

	FMcpRemoteFetchBudget Budget(5, 3);
	const double T = 1000.0;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestTrue(TEXT("unknown apps' documents are fetched up to their share"), Budget.Take(false, T + Index));
	}
	TestFalse(TEXT("past it, another unknown app waits"), Budget.Take(false, T + 3.0));
	TestTrue(TEXT("while a signed-in app's document is still fetched"), Budget.Take(true, T + 3.0));
	TestTrue(TEXT("up to the minute's total"), Budget.Take(true, T + 4.0));
	TestFalse(TEXT("which holds for everyone"), Budget.Take(true, T + 5.0));
	TestFalse(TEXT("a fetch is counted for a whole minute"), Budget.Take(false, T + 59.5));
	TestTrue(TEXT("and then given back"), Budget.Take(false, T + 60.0));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteDocumentCacheTest,
	"EngineWire.RemoteAccess.Clients.DocumentCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// While an app's document cannot be fetched, the last one fetched keeps its sign-ins going for six hours; the room all
// clients share for assertions is told apart from one client's own.
bool FMcpRemoteDocumentCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Url = TEXT("https://app.example/client.json");
	const TSharedPtr<FJsonObject> Doc = MakeShared<FJsonObject>(), Newer = MakeShared<FJsonObject>();
	FMcpRemoteDocumentCache Cache(600.0, 4);
	TSharedPtr<FJsonObject> Out;
	FString Error;
	bool bFailed = true;
	const double T = 1000.0, Grace = FMcpRemoteDocumentCache::LastGoodSeconds;
	Cache.Keep(Url, Doc, FString(), T);
	TestTrue(TEXT("a document is answered within its life"),
		Cache.Find(Url, 600.0, T + 10.0, Out, Error, bFailed) && Out == Doc && !bFailed);
	TestFalse(TEXT("and fetched again after it"), Cache.Find(Url, 600.0, T + 600.0, Out, Error, bFailed));
	Cache.Keep(Url, nullptr, TEXT("not now"), T + 600.0);
	TestTrue(TEXT("a failed fetch is answered for 30 seconds"),
		Cache.Find(Url, 600.0, T + 610.0, Out, Error, bFailed) && bFailed);
	TestTrue(TEXT("with the last document fetched and the failure"), Out == Doc && Error == TEXT("not now"));
	TestFalse(TEXT("then it is fetched again"), Cache.Find(Url, 600.0, T + 631.0, Out, Error, bFailed));
	TestTrue(TEXT("the last document stays usable for six hours"), Cache.LastGood(Url, T + Grace - 1.0) == Doc);
	TestFalse(TEXT("and no longer"), Cache.LastGood(Url, T + Grace).IsValid());
	Cache.Keep(Url, nullptr, TEXT("not now"), T + Grace + 1.0);
	TestTrue(TEXT("past them a failure has no document"),
		Cache.Find(Url, 600.0, T + Grace + 2.0, Out, Error, bFailed) && !Out.IsValid());
	Cache.Keep(Url, Newer, FString(), T + Grace + 40.0);
	TestTrue(TEXT("a newer document takes its place"),
		Cache.Find(Url, 600.0, T + Grace + 41.0, Out, Error, bFailed) && Out == Newer);

	FMcpRemoteAssertionLedger::FLimits Limits;
	Limits.PerClient = 1;
	Limits.Shared = 2;
	Limits.Floor = 1;
	Limits.Ceiling = 2;
	FMcpRemoteAssertionLedger Ledger(Limits);
	const int64 Now = 1700000000;
	bool bNoRoom = true;
	const double Exp = static_cast<double>(Now + 300);
	const TOptional<double> NoNbf;
	TestTrue(TEXT("a client's assertion is taken"), Ledger.Take(TEXT("a"), TEXT("1"), Exp, NoNbf, Now, Error, &bNoRoom) && !bNoRoom);
	TestTrue(TEXT("past its own room it is refused, as its own"),
		!Ledger.Take(TEXT("a"), TEXT("2"), Exp, NoNbf, Now, Error, &bNoRoom) && !bNoRoom);
	TestTrue(TEXT("another client's is taken"), Ledger.Take(TEXT("b"), TEXT("1"), Exp, NoNbf, Now, Error, &bNoRoom));
	TestTrue(TEXT("past the room all share, the refusal says so"),
		!Ledger.Take(TEXT("c"), TEXT("1"), Exp, NoNbf, Now, Error, &bNoRoom) && bNoRoom);
	return true;
}
#endif
