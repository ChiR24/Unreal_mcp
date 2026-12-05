// McpSearchGoalTests.cpp — search's goal lists the capabilities that do the whole task (Search/McpSearchGoal.cpp).

#include "MCP/Gateway/Search/McpSearchGoal.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
TSharedPtr<FJsonObject> GoalTestSearch(const TCHAR* Query, const TCHAR* Goal, int32 Offset = 0)
{
	FMcpDiscoveryQuery Input;
	Input.Query = Query;
	Input.Goal = Goal;
	Input.Offset = Offset;
	const auto Enabled = [](const FString&) { return true; };
	return McpSearchWithGoal(McpGatewaySearchCapabilities(Input, FMcpCapabilityStore::Get(), Enabled), Input, FMcpCapabilityStore::Get(), Enabled);
}

TArray<FString> GoalTestIds(const TSharedPtr<FJsonObject>& Out, const TCHAR* Field)
{
	TArray<FString> Ids;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Out.IsValid() && Out->TryGetArrayField(Field, Rows) && Rows)
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows) Ids.Add(Row->AsObject()->GetStringField(TEXT("capability")));
	}
	return Ids;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSearchGoalTest, "EngineWire.Gateway.SearchGoal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchGoalTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("capability store is ready"), FMcpCapabilityStore::Get().IsReady())) return false;
	// A step searched for, the whole job in goal: the job's capability comes back beside the step's rows.
	const TSharedPtr<FJsonObject> Out = GoalTestSearch(TEXT("list actors level"), TEXT("line up these crates along the x axis"));
	const TArray<FString> ForGoal = GoalTestIds(Out, TEXT("forGoal"));
	TestTrue(TEXT("forGoal names align_actors"), ForGoal.Contains(TEXT("control_actor.align_actors")));
	TestTrue(TEXT("at most McpSearchGoalRows rows"), ForGoal.Num() <= McpSearchGoalRows);
	const TArray<FString> Results = GoalTestIds(Out, TEXT("results"));
	for (int32 Index = 0; Index < FMath::Min(Results.Num(), McpSearchGoalRows); ++Index)
	{
		TestFalse(TEXT("a row the query shows first is not listed again"), ForGoal.Contains(Results[Index]));
	}
	TestFalse(TEXT("no goal, no forGoal"), GoalTestSearch(TEXT("list actors level"), TEXT(""))->HasField(TEXT("forGoal")));
	TestFalse(TEXT("a later page carries no forGoal"), GoalTestSearch(TEXT("list actors level"), TEXT("line up these crates"), 3)->HasField(TEXT("forGoal")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
