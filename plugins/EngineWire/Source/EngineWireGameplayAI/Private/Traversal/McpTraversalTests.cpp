// Copyright (c) 2025 EngineWire Contributors

#include "Traversal/McpTraversal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTraversalTest, "EngineWire.GameplayAI.Traversal",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTraversalTest::RunTest(const FString& Parameters)
{
	using namespace McpTraversal;
	FMoves Moves;
	Moves.JumpCmS = 420.0;
	Moves.GravityCmS2 = 980.0;
	TestEqual(TEXT("apex: v^2 / 2g"), Moves.Apex(), 90.0, 1e-9);
	double Seconds = 0.0;
	TestTrue(TEXT("level: lands"), LandingSeconds(420.0, 0.0, 980.0, Seconds));
	TestEqual(TEXT("level: 2v / g"), Seconds, 840.0 / 980.0, 1e-12);
	TestTrue(TEXT("apex: lands"), LandingSeconds(420.0, 90.0, 980.0, Seconds));
	TestEqual(TEXT("apex: at the top, v / g"), Seconds, 420.0 / 980.0, 1e-12);
	TestFalse(TEXT("over the apex: never"), LandingSeconds(420.0, 90.5, 980.0, Seconds));
	TestFalse(TEXT("no gravity: never"), LandingSeconds(420.0, 0.0, 0.0, Seconds));
	// Down 200 with no jump: sqrt(2 * 200 / 980); and with one, the feet come back to -200 at that time.
	TestTrue(TEXT("drop: lands"), LandingSeconds(0.0, -200.0, 980.0, Seconds));
	TestEqual(TEXT("drop: sqrt(2h / g)"), Seconds, FMath::Sqrt(400.0 / 980.0), 1e-12);
	for (const double Rise : {-350.0, -40.0, 0.0, 30.0, 89.0})
	{
		TestTrue(FString::Printf(TEXT("rise %.0f: lands"), Rise), LandingSeconds(420.0, Rise, 980.0, Seconds));
		TestEqual(FString::Printf(TEXT("rise %.0f: the feet are there"), Rise), 420.0 * Seconds - 0.5 * 980.0 * Seconds * Seconds, Rise, 1e-9);
		TestTrue(FString::Printf(TEXT("rise %.0f: on the way down"), Rise), Seconds >= 420.0 / 980.0 - 1e-12);
	}
	return true;
}
#endif
