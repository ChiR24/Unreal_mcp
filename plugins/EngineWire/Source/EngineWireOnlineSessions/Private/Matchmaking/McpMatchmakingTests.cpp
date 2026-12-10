// Copyright (c) 2025 EngineWire Contributors

#include "Matchmaking/McpMatchmaking.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatchmakingTest, "EngineWire.Online.Matchmaking", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool MmHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	return Result->GetArrayField(Field).ContainsByPredicate([Check](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("check")) == Check; });
}
} // namespace

bool FMcpMatchmakingTest::RunTest(const FString& Parameters)
{
	McpMatchmaking::FRound Round;
	Round.Subsystem = TEXT("EOS");
	Round.MaxPlayers = Round.OpenSlots = 4;
	Round.bCreated = Round.bSearched = Round.bFound = Round.bConnect = Round.bGamePort = true;
	Round.ConnectString = TEXT("10.0.0.2:7777");
	TestEqual(TEXT("a sound round"), McpMatchmaking::Verify(Round)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestTrue(TEXT("listed"), McpMatchmaking::NotJoinableReason(Round).IsEmpty());

	Round.Missing = {TEXT("SKILL")};
	Round.Mismatched = {TEXT("MODE: duel, came back race")};
	Round.bGamePort = false;
	Round.ResultsOffQuery = 2;
	const TSharedPtr<FJsonObject> Bad = McpMatchmaking::Verify(Round);
	TestTrue(TEXT("hidden attribute"), MmHas(Bad, TEXT("problems"), TEXT("attribute_not_advertised")));
	TestTrue(TEXT("changed attribute"), MmHas(Bad, TEXT("problems"), TEXT("attribute_mismatch")));
	TestTrue(TEXT("no port"), MmHas(Bad, TEXT("problems"), TEXT("no_game_port")));
	TestTrue(TEXT("filters ignored"), MmHas(Bad, TEXT("notes"), TEXT("query_filters_ignored")));
	TestFalse(TEXT("not LAN only off Null"), MmHas(Bad, TEXT("notes"), TEXT("lan_only")));

	McpMatchmaking::FRound Hidden;
	Hidden.bCreated = Hidden.bSearched = true;
	Hidden.bAdvertise = Hidden.bLan = false;
	Hidden.MaxPlayers = 4;
	TestTrue(TEXT("not advertised is not listed"), MmHas(McpMatchmaking::Verify(Hidden), TEXT("problems"), TEXT("not_joinable")));
	TestFalse(TEXT("and not also not_found"), MmHas(McpMatchmaking::Verify(Hidden), TEXT("problems"), TEXT("not_found")));
	Hidden.bAdvertise = true;
	Hidden.OpenSlots = 0;
	TestTrue(TEXT("full is not listed"), MmHas(McpMatchmaking::Verify(Hidden), TEXT("problems"), TEXT("not_joinable")));
	Hidden.OpenSlots = 3;
	TestTrue(TEXT("listed but not found"), MmHas(McpMatchmaking::Verify(Hidden), TEXT("problems"), TEXT("not_found")));
	McpMatchmaking::FJoin& Join = Round.Join;
	Join.bAsked = Join.bJoined = Join.bLaunched = true;
	TestTrue(TEXT("a client that never arrives"), MmHas(McpMatchmaking::Verify(Round), TEXT("problems"), TEXT("client_not_connected")));
	Join.bConnected = true;
	TestTrue(TEXT("connected but no login"), MmHas(McpMatchmaking::Verify(Round), TEXT("problems"), TEXT("client_not_logged_in")));
	Join.bLoggedIn = true;
	Join.ActorChannels = 12;
	Join.PacketsFromClient = 90;
	TestFalse(TEXT("no pawn given is judged on channels and packets"), MmHas(McpMatchmaking::Verify(Round), TEXT("problems"), TEXT("not_replicating")));
	Join.bPawnGiven = true;
	TestTrue(TEXT("no pawn acknowledgement is not replicating"), MmHas(McpMatchmaking::Verify(Round), TEXT("problems"), TEXT("not_replicating")));
	Join.bPawnAcknowledged = true;
	const TSharedPtr<FJsonObject> Joined = McpMatchmaking::Verify(Round);
	TestFalse(TEXT("a replicating client"), MmHas(Joined, TEXT("problems"), TEXT("not_replicating")) || MmHas(Joined, TEXT("problems"), TEXT("client_not_connected")));
	TestTrue(TEXT("join reported"), Joined->GetObjectField(TEXT("join"))->GetBoolField(TEXT("pawnAcknowledged")));
	McpMatchmaking::FJoin Outside;
	Outside.bAsked = true;
	Outside.Error = TEXT("a join needs Play");
	Hidden.Join = Outside;
	TestTrue(TEXT("a join outside Play fails"), MmHas(McpMatchmaking::Verify(Hidden), TEXT("problems"), TEXT("join_failed")));
	McpMatchmaking::FRound Refused;
	TestTrue(TEXT("create failed"), MmHas(McpMatchmaking::Verify(Refused), TEXT("problems"), TEXT("create_failed")));
	return true;
}
#endif
