// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Roads/McpRoadNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRoadNetworkTest, "EngineWire.Environment.RoadNetwork",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: four sites at a square's corners and one at its centre, each road as long as its line except where a
// cliff makes it a detour or no road at all; the tree is the minimum spanning tree of the roads that can be built.
bool FMcpRoadNetworkTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpRoadNetwork;
    const TArray<FVector2D> Sites = {{0.0, 0.0}, {1000.0, 0.0}, {1000.0, 1000.0}, {0.0, 1000.0}, {500.0, 500.0}};
    const auto Road = [&](const FPair& Pair) -> double
    {
        // The centre is cut off from site 0 by a cliff, and from site 2 the road to it winds three times its line.
        if ((Pair.A == 0 && Pair.B == 4))
        {
            return -1.0;
        }
        const double Line = FVector2D::Distance(Sites[Pair.A], Sites[Pair.B]);
        return Pair.A == 2 && Pair.B == 4 ? 3.0 * Line : Line;
    };
    FPlanner Planner(Sites, 4);
    FPair Pair;
    double Total = 0.0;
    while (Planner.Next(Pair))
    {
        Planner.Resolve(Road(Pair));
    }
    for (const FPair& Taken : Planner.Chosen())
    {
        Total += Road(Taken);
    }
    // Centre to 1 and 3 (707 each), then 1 to 2 (1000): 0 joins by 0-1 or 0-3 (1000).
    TestEqual(TEXT("four roads join five sites"), Planner.Chosen().Num(), 4);
    TestEqual(TEXT("one group"), Planner.Groups().Num(), 1);
    TestEqual(TEXT("the minimum spanning tree's length"), Total, 2.0 * FMath::Sqrt(500000.0) + 2000.0, 1e-6);
    TestEqual(TEXT("the cliff refused"), Planner.Failed().Num(), 1);
    TestTrue(TEXT("lazy: fewer searches than candidates"), Planner.Searches() < 10);

    // Two sites no road joins: two groups, and the planner stops once no pair is left to try.
    FPlanner Apart({{0.0, 0.0}, {5000.0, 0.0}}, 3);
    int32 Tries = 0;
    while (Apart.Next(Pair) && Tries < 10)
    {
        Apart.Resolve(-1.0);
        ++Tries;
    }
    TestEqual(TEXT("one try, then nothing left"), Tries, 1);
    TestEqual(TEXT("two groups"), Apart.Groups().Num(), 2);
    return true;
}
#endif
