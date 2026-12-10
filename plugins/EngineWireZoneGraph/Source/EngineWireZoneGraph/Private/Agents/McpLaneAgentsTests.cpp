// Copyright (c) 2025 EngineWire Contributors

#include "Agents/McpLaneAgents.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLaneAgentsTest, "EngineWire.ZoneGraph.LaneAgents",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpLaneAgents::FSample Agent(uint64 Id, const FVector& At, int64 Lane, double OffLaneCm = 0.0)
{
	McpLaneAgents::FSample Each;
	Each.Id = Id;
	Each.At = At + FVector(0.0, OffLaneCm, 0.0);
	Each.LaneAt = At;
	Each.HalfWidthCm = 175.0;
	Each.RadiusCm = 40.0;
	Each.Lane = Lane;
	Each.bOnLane = Lane != INDEX_NONE;
	return Each;
}

bool Has(const TSharedPtr<FJsonObject>& Verdict, const FString& Check, int32 Count)
{
	for (const TSharedPtr<FJsonValue>& Row : Verdict->GetArrayField(TEXT("problems")))
	{
		if (Row->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))) == Count;
		}
	}
	return Count == 0;
}
} // namespace

bool FMcpLaneAgentsTest::RunTest(const FString& Parameters)
{
	using namespace McpLaneAgents;
	// Two agents walk 140 cm/s along lanes 1 then 2 for ten seconds, apart.
	TArray<FSnapshot> Walk;
	for (int32 Step = 0; Step <= 20; ++Step)
	{
		FSnapshot& Snapshot = Walk.AddDefaulted_GetRef();
		Snapshot.Seconds = Step * 0.5;
		const double X = 70.0 * Step;
		Snapshot.Agents.Add(Agent(1, FVector(X, 0.0, 0.0), Step < 10 ? 1 : 2));
		Snapshot.Agents.Add(Agent(2, FVector(X, 1000.0, 0.0), 3));
	}
	const TSharedPtr<FJsonObject> Ok = Judge(Walk, 4, FJudgeOptions());
	TestEqual(TEXT("walk: ok"), Ok->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("walk: both moved"), static_cast<int32>(Ok->GetNumberField(TEXT("moving"))), 2);
	TestTrue(TEXT("walk: 140 cm/s"), FMath::IsNearlyEqual(Ok->GetNumberField(TEXT("meanSpeedCmS")), 140.0, 1.0));
	TestEqual(TEXT("walk: three lanes driven"), static_cast<int32>(Ok->GetNumberField(TEXT("lanesDriven"))), 3);

	// One stands at a lane end, one drifts 400 cm off its lane, one has none, and two meet head on.
	TArray<FSnapshot> Bad;
	for (int32 Step = 0; Step <= 20; ++Step)
	{
		FSnapshot& Snapshot = Bad.AddDefaulted_GetRef();
		Snapshot.Seconds = Step * 0.5;
		Snapshot.Agents.Add(Agent(1, FVector(500.0, 0.0, 0.0), 1));
		Snapshot.Agents.Add(Agent(2, FVector(70.0 * Step, 3000.0, 0.0), 2, Step > 10 ? 400.0 : 0.0));
		Snapshot.Agents.Add(Agent(3, FVector(70.0 * Step, 6000.0, 0.0), INDEX_NONE));
		Snapshot.Agents.Add(Agent(4, FVector(70.0 * Step, 9000.0, 0.0), 3));
		Snapshot.Agents.Add(Agent(5, FVector(1400.0 - 70.0 * Step, 9000.0, 0.0), 4));
	}
	const TSharedPtr<FJsonObject> Problems = Judge(Bad, 4, FJudgeOptions());
	TestEqual(TEXT("bad: problems"), Problems->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	TestTrue(TEXT("bad: one stuck"), Has(Problems, TEXT("stuck"), 1));
	TestTrue(TEXT("bad: one off its lane"), Has(Problems, TEXT("off_lane"), 1));
	TestTrue(TEXT("bad: one without a lane"), Has(Problems, TEXT("no_lane"), 1));
	TestTrue(TEXT("bad: one pair through each other"), Has(Problems, TEXT("overlap"), 1));

	// A watch cut short (three samples, 1 s): a walker going one way at 150 cm/s is moving; one standing is stuck.
	TArray<FSnapshot> Short;
	for (int32 Step = 0; Step <= 2; ++Step)
	{
		FSnapshot& Snapshot = Short.AddDefaulted_GetRef();
		Snapshot.Seconds = Step * 0.5;
		Snapshot.Agents.Add(Agent(1, FVector(75.0 * Step, 0.0, 0.0), 1));
		Snapshot.Agents.Add(Agent(2, FVector(0.0, 3000.0, 0.0), 2));
	}
	const TSharedPtr<FJsonObject> Brief = Judge(Short, 4, FJudgeOptions());
	TestEqual(TEXT("short: the steady walker moves"), static_cast<int32>(Brief->GetNumberField(TEXT("moving"))), 1);
	TestTrue(TEXT("short: the one standing is stuck"), Has(Brief, TEXT("stuck"), 1));

	const TSharedPtr<FJsonObject> None = Judge({}, 4, FJudgeOptions());
	TestTrue(TEXT("none: no agents"), Has(None, TEXT("no_agents"), 1));
	return true;
}
#endif
