// Copyright (c) 2025 EngineWire Contributors

#include "Dmx/McpDmxPatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDmxPatchTest, "EngineWire.Cinematics.DmxPatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDmxPatchTest::RunTest(const FString& Parameters)
{
	using namespace McpDmxPatch;
	{
		TArray<FPatch> Rig = {{TEXT("Wash1"), 1, 1, 16}, {TEXT("Wash2"), 1, 10, 16}, {TEXT("Spot"), 1, 500, 20}, {TEXT("Par"), 2, 1, 7}};
		const TArray<FClash> Clashes = Check(Rig);
		TestEqual(TEXT("two clashes: an overlap and a patch past 512"), Clashes.Num(), 2);
		TestEqual(TEXT("the washes share channels 10 to 16"), Clashes[0].Channels, 7);
		TestEqual(TEXT("from channel 10"), Clashes[0].FirstChannel, 10);
		TestEqual(TEXT("the spot (500 to 519) runs 7 channels past 512"), Clashes[1].Channels, 7);
		TestEqual(TEXT("and stands alone"), Clashes[1].B, (int32)INDEX_NONE);
	}
	{
		// Fixed patches stay; new ones fill the gaps first fit, in order, spilling to the next universe.
		TArray<FPatch> Rig = {{TEXT("Fixed"), 1, 11, 10}, {TEXT("A"), 1, 0, 10}, {TEXT("B"), 1, 0, 5}, {TEXT("C"), 1, 0, 500}};
		FString Error;
		TestTrue(TEXT("everything fits in two universes"), Assign(Rig, 1, 2, Error));
		TestEqual(TEXT("A takes 1-10, before the fixed patch"), Rig[1].Address, 1);
		TestEqual(TEXT("B takes 21-25"), Rig[2].Address, 21);
		TestEqual(TEXT("C cannot fit the rest of universe 1 and starts universe 2"), Rig[3].Universe, 2);
		TestEqual(TEXT("at channel 1"), Rig[3].Address, 1);
		TestEqual(TEXT("and nothing clashes"), Check(Rig).Num(), 0);
		TArray<FPatch> TooBig = {{TEXT("Huge"), 1, 0, 600}};
		TestFalse(TEXT("a 600 channel fixture fits no universe"), Assign(TooBig, 1, 4, Error));
	}
	{
		// A typeless existing patch (verify's no_fixture_type) takes no channels and never blocks the new ones.
		TArray<FPatch> Rig = {{TEXT("Typeless"), 1, 0, 0, true}, {TEXT("Fixed"), 1, 1, 8}, {TEXT("New"), 1, 0, 4}};
		FString Error;
		TestTrue(TEXT("the new fixture is placed despite the unusable patch"), Assign(Rig, 1, 1, Error));
		TestEqual(TEXT("after the fixed patch"), Rig[2].Address, 9);
		TestEqual(TEXT("the unusable patch keeps no address"), Rig[0].Address, 0);
		TestEqual(TEXT("and is no clash"), Check(Rig).Num(), 0);
	}
	return true;
}
#endif
