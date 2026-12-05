// Copyright (c) 2025 EngineWire Contributors

#include "Water/McpBuoyancy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBuoyancyTest, "EngineWire.World.Buoyancy",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBuoyancyTest::RunTest(const FString& Parameters)
{
	using namespace McpBuoyancy;
	TestEqual(TEXT("a sphere fully under is 4/3 pi r^3"), CapVolume(10.0, 20.0), 4.0 / 3.0 * PI * 1000.0, 1e-6);
	TestEqual(TEXT("half under is half"), CapVolume(10.0, 10.0), 2.0 / 3.0 * PI * 1000.0, 1e-6);
	// Four pontoons at the corners of a square round the centre of mass share the weight equally.
	TArray<FPontoon> Raft = {{FVector(100, 100, -50), 50}, {FVector(-100, 100, -50), 50}, {FVector(100, -100, -50), 50}, {FVector(-100, -100, -50), 50}};
	const TArray<double> Share = Shares(Raft);
	TestEqual(TEXT("raft: equal shares of 1/4"), Share[2], 0.25, 1e-9);
	// A coefficient that floats a 100 kg raft exactly half under: 100 x 980 = C x (2/3 pi 50^3).
	const double Half = 100.0 * 980.0 / (2.0 / 3.0 * PI * 125000.0);
	TestEqual(TEXT("raft: the coefficient for a half draft"), CoefficientForDraft(Raft, 100.0, 50.0), Half, 1e-6);
	const FRest AtHalf = Rest(Raft, Half, 1e12, 100.0);
	TestTrue(TEXT("raft: it floats"), AtHalf.bFloats);
	TestEqual(TEXT("raft: with the water line at the pontoons' middle"), AtHalf.WaterLineZ, -50.0, 0.01);
	TestEqual(TEXT("raft: half under"), AtHalf.Submerged, 0.5, 1e-4);
	const FRest Sinks = Rest(Raft, Half * 0.4, 1e12, 100.0);
	TestFalse(TEXT("raft: 40% of that coefficient cannot hold it (full sphere is 2x half)"), Sinks.bFloats);
	const FRest Capped = Rest(Raft, Half, 0.5 * 100.0 * 980.0, 100.0);
	TestFalse(TEXT("raft: MaxBuoyantForce at half the weight per pontoon share sinks it"), Capped.bFloats);
	// Two pontoons both ahead of the centre of mass cannot balance it: one share is negative.
	TArray<FPontoon> Bow = {{FVector(100, 0, 0), 50}, {FVector(300, 0, 0), 50}};
	const FRest Tips = Rest(Bow, Half, 1e12, 100.0);
	TestFalse(TEXT("bow: pontoons all on one side tip it over"), Tips.bStable);
	return true;
}
#endif
