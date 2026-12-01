// Copyright (c) 2025 EngineWire Contributors

#include "Lanes/McpLanes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLanesTest, "EngineWire.ZoneGraph.Lanes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A lane from A to B in N straight pieces.
McpLanes::FLane Straight(const FVector& A, const FVector& B, int32 Zone)
{
	McpLanes::FLane Lane;
	Lane.Zone = Zone;
	Lane.Width = 350.0f;
	for (int32 I = 0; I <= 4; ++I)
	{
		Lane.Points.Add(FMath::Lerp(A, B, I / 4.0));
	}
	return Lane;
}
} // namespace

bool FMcpLanesTest::RunTest(const FString& Parameters)
{
	using namespace McpLanes;
	// A ring of four lanes and a spur off it that leads nowhere.
	FGraph Ring;
	const FVector C[4] = {FVector(0, 0, 0), FVector(1000, 0, 0), FVector(1000, 1000, 0), FVector(0, 1000, 0)};
	for (int32 I = 0; I < 4; ++I)
	{
		Ring.Lanes.Add(Straight(C[I], C[(I + 1) % 4], I));
		Ring.Lanes.Last().Next = {(I + 1) % 4};
	}
	Ring.Lanes.Add(Straight(C[1], FVector(2000, 0, 0), 4));
	Ring.Lanes[0].Next.Add(4);
	Ring.Zones = {{0}, {1}, {2}, {3}, {4}};
	Ring.Finish();
	int32 Largest = INDEX_NONE, Count = 0;
	const TArray<int32> Part = Components(Ring, Largest, Count);
	TestEqual(TEXT("components: the ring and the spur"), Count, 2);
	TestTrue(TEXT("components: the ring is the largest"), Part[0] == Largest && Part[3] == Largest && Part[4] != Largest);
	TestEqual(TEXT("length"), Ring.Lanes[0].Length, 1000.0);
	// The circle through three points 100 apart on a 500 radius circle.
	TArray<FVector> Arc;
	for (int32 I = 0; I <= 20; ++I)
	{
		Arc.Add(FVector(500.0 * FMath::Cos(I * 0.2), 500.0 * FMath::Sin(I * 0.2), 0.0));
	}
	FVector At;
	TestTrue(TEXT("radius: a 500 cm arc"), FMath::IsNearlyEqual(TightestRadius(Arc, 50.0, At), 500.0, 5.0));
	TestTrue(TEXT("radius: a straight lane has none"), TightestRadius(Ring.Lanes[0].Points, 50.0, At) > 1e9);
	// An intersection: two lanes cross, two merge into one end; a lane beside them conflicts with neither.
	FGraph Cross;
	Cross.Lanes.Add(Straight(FVector(-500, 0, 0), FVector(500, 0, 0), 0));
	Cross.Lanes.Add(Straight(FVector(0, -500, 0), FVector(0, 500, 0), 0));
	Cross.Lanes.Add(Straight(FVector(-500, 300, 0), FVector(500, 0, 0), 0));
	Cross.Lanes.Add(Straight(FVector(-500, 800, 0), FVector(500, 800, 0), 0));
	Cross.Zones = {{0, 1, 2, 3}};
	Cross.Finish();
	const TArray<TArray<int32>> With = Conflicts(Cross);
	TestTrue(TEXT("conflicts: crossing lanes"), With[0].Contains(1) && With[1].Contains(0));
	TestTrue(TEXT("conflicts: merging lanes"), With[0].Contains(2));
	TestTrue(TEXT("conflicts: a lane beside them has none"), With[3].IsEmpty());
	// Roads: an L of two roads meeting end to end at a corner is one intersection; a road ending on another's middle
	// cuts that one into two, and the three pieces meet at one intersection.
	FPlan Plan;
	TArray<FRoad> Roads;
	Roads.Add({TEXT("Main"), {FVector(0, 0, 0), FVector(5000, 0, 0)}, false});
	Roads.Add({TEXT("Side"), {FVector(2500, 0, 0), FVector(2500, 4000, 0)}, false});
	for (FRoad& Road : Roads)
	{
		TArray<FVector> Dense;
		for (int32 I = 0; I <= 50; ++I)
		{
			Dense.Add(FMath::Lerp(Road.Points[0], Road.Points[1], I / 50.0));
		}
		Road.Points = Dense;
	}
	PlanRoads(Roads, 300.0, 700.0, Plan);
	TestEqual(TEXT("roads: a T makes three pieces"), Plan.Pieces.Num(), 3);
	const FNode* Junction = Plan.Nodes.FindByPredicate([](const FNode& N) { return N.bJunction; });
	TestTrue(TEXT("roads: one intersection with three connectors"), Junction && Junction->Connectors.Num() == 3 && Junction->At.Equals(FVector(2500, 0, 0), 1.0));
	for (const FConnector& Each : Junction ? Junction->Connectors : TArray<FConnector>())
	{
		TestTrue(TEXT("roads: each connector 700 cm out, facing in"), FMath::IsNearlyEqual(FVector::Dist(Each.At, Junction->At), 700.0, 1.0)
			&& FVector::DotProduct(Each.Inward, (Junction->At - Each.At).GetSafeNormal()) > 0.99);
	}
	TestEqual(TEXT("roads: the first half of Main runs into the intersection, the rest out"), Junction ? Junction->Connectors.FilterByPredicate([](const FConnector& C) { return C.bEnters; }).Num() : 0, 1);
	TestEqual(TEXT("roads: three dead ends"), Plan.Nodes.FilterByPredicate([](const FNode& N) { return N.Ends.Num() == 1; }).Num(), 3);
	// Traffic: cars circle the ring forever; on the spur they are stranded.
	FTrafficOptions O;
	O.Vehicles = 3;
	O.Seconds = 60.0;
	Ring.Lanes[0].Next = {1};
	const FTraffic Loop = Simulate(Ring, Conflicts(Ring), O);
	TestTrue(TEXT("traffic: cars keep moving on a ring"), Loop.GridlockAt < 0.0 && Loop.Trips > 10 && Loop.MeanSpeedCmS > 100.0);
	return true;
}
#endif
