// McpRemoteSignInRoomTests.cpp — the room sign-ins in progress share. Anyone who can reach the editor's address can
// start sign-ins for any app, whose client_id is public: one app's many never end another app's, apps not signed in
// share 32, a sign-in the owner acted on (asked about in the editor, or through a connect link) never makes room for
// another, and neither does an app's only sign-in nobody acted on yet. Each case runs on a store of its own
// (McpRemoteStore::FTestScope), so the owner's apps are never seen.

#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Tests/RemoteAccess/McpRemoteSignInTesting.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteSignInRoomKeepsTest,
	"EngineWire.RemoteAccess.SignIn.RoomKeepsAsked",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteSignInRoomKeepsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteSignInTest;
	using namespace McpRemoteSignInRoomTest;
	const FString Resource = TEXT("https://editor.example.test/mcp");
	{
		// The owner's sign-in waits for the click in the editor; a stranger then starts sign-ins naming the same app.
		const McpRemoteStore::FTestScope Isolated;
		const FString App = NewClientId();
		const FString Asked = OpenSignIn(App, Resource);
		TestTrue(TEXT("the owner is asked in the editor"), McpRemoteStore::AskOwner(Asked, ReadWriteIn(TEXT("/Game"))));
		TArray<FString> Stranger;
		for (int32 Index = 0; Index < 10; ++Index)
		{
			Stranger.Add(OpenSignIn(App, Resource));
		}
		TestTrue(TEXT("10 more sign-ins for the same app leave the one the owner was asked about"), IsLive(Asked));
		TestEqual(TEXT("and keep 3 of theirs, the newest"), LiveOf(Stranger), 3);
		TestTrue(TEXT("its newest"), IsLive(Stranger.Last()) && !IsLive(Stranger[6]));
		for (const FString& Id : Stranger)
		{
			McpRemoteStore::AskOwner(Id, ReadWriteIn(TEXT("/Game")));
		}
		bool bBusy = false;
		FMcpRemotePending Fifth;
		Fifth.ClientId = App;
		TestTrue(TEXT("with all 4 asked about in the editor, a fifth is refused for now"),
			McpRemoteStore::AddPending(Fifth, &bBusy).IsEmpty() && bBusy);
		TestTrue(TEXT("and none of the 4 ends"), IsLive(Asked) && LiveOf(Stranger) == 3);
		FMcpRemotePending Linked = Fifth;
		Linked.bThroughLink = true;
		const FString Link = McpRemoteStore::AddPending(Linked);
		TestTrue(TEXT("a sign-in through a connect link has room however many the app holds"), IsLive(Link));
		TestTrue(TEXT("without taking another's place"), IsLive(Asked) && LiveOf(Stranger) == 3);
	}
	{
		// 32 sign-ins of apps not signed in, one app's older one through a connect link, which is not of the 32.
		const McpRemoteStore::FTestScope Isolated;
		const FString App = NewClientId();
		FMcpRemotePending Linked;
		Linked.ClientId = App;
		Linked.bThroughLink = true;
		const FString Link = McpRemoteStore::AddPending(Linked);
		TArray<FString> Room = { OpenSignIn(App, Resource) };
		for (int32 Index = 0; Index < 31; ++Index)
		{
			Room.Add(OpenSignIn(NewClientId(), Resource));
		}
		TestEqual(TEXT("32 sign-ins hold the room"), LiveOf(Room), 32);
		const FString Newest = OpenSignIn(App, Resource);
		TestTrue(TEXT("full, the app's new sign-in takes the place of its own oldest"), IsLive(Newest) && !IsLive(Room[0]));
		TestTrue(TEXT("not of the one through its connect link"), IsLive(Link));
		TestEqual(TEXT("and the room stays at 32"), LiveOf(Room) + 1, 32);
	}
	{
		// The owner on the approval page of an app with an older sign-in asked about in the editor, and apps holding one
		// each filling the rest of the room: a new app finds none to give up.
		const McpRemoteStore::FTestScope Isolated;
		const FString App = NewClientId();
		const FString Asked = OpenSignIn(App, Resource);
		McpRemoteStore::AskOwner(Asked, ReadWriteIn(TEXT("/Game")));
		const FString Page = OpenSignIn(App, Resource);
		TArray<FString> Singles;
		for (int32 Index = 0; Index < 30; ++Index)
		{
			Singles.Add(OpenSignIn(NewClientId(), Resource));
		}
		bool bBusy = false;
		FMcpRemotePending Late;
		Late.ClientId = NewClientId();
		TestTrue(TEXT("with each app holding one sign-in nobody acted on, a new app is refused for now"),
			McpRemoteStore::AddPending(Late, &bBusy).IsEmpty() && bBusy);
		TestTrue(TEXT("and the owner's approval page stays, with the sign-in asked about"),
			IsLive(Page) && IsLive(Asked) && LiveOf(Singles) == 30);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
