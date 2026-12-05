// Copyright (c) 2025 EngineWire Contributors

#include "Structure/McpSupportGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSupportGraphTest, "EngineWire.Physics.SupportGraph",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSupportGraphTest::RunTest(const FString& Parameters)
{
	using namespace McpSupportGraph;
	{
		// A column of four 10 kg blocks on the ground: each block holds up every block above it.
		FGraph Column;
		Column.Mass = {10, 10, 10, 10};
		Column.Anchored = {true, false, false, false};
		Column.Contacts = {{0, 1}, {1, 2}, {2, 3}};
		const FSupport Support = Analyse(Column);
		TestEqual(TEXT("column: nothing floats"), Support.Unsupported.Num(), 0);
		TestEqual(TEXT("column: three blocks bear load (the top one holds nothing)"), Support.Bearing.Num(), 3);
		TestEqual(TEXT("column: the bottom block holds the three above it"), Support.Bearing[0].HeldMass, 30.0);
		TestEqual(TEXT("column: and it is block 0"), Support.Bearing[0].Piece, 0);
	}
	{
		// An arch on two feet: a keystone on two legs is held either way, so no leg bears it alone; a floating beam falls.
		FGraph Arch;
		Arch.Mass = {50, 50, 20, 5};
		Arch.Anchored = {true, true, false, false};
		Arch.Contacts = {{0, 2}, {1, 2}};
		const FSupport Support = Analyse(Arch);
		TestEqual(TEXT("arch: the keystone is held two ways, so no piece bears it alone"), Support.Bearing.Num(), 0);
		TestEqual(TEXT("arch: the beam touching nothing is unsupported"), Support.Unsupported.Num(), 1);
		TestEqual(TEXT("arch: 5 kg would fall"), Support.UnsupportedMass, 5.0);
		TestEqual(TEXT("arch: two groups of touching pieces"), Support.Components, 2);
	}
	{
		// A bridge deck on one pier: the pier holds the deck and the lamp on it.
		FGraph Deck;
		Deck.Mass = {100, 200, 1};
		Deck.Anchored = {true, false, false};
		Deck.Contacts = {{0, 1}, {1, 2}, {1, 2}};
		const FSupport Support = Analyse(Deck);
		TestEqual(TEXT("deck: the pier holds 201 kg"), Support.Bearing[0].HeldMass, 201.0);
		TestEqual(TEXT("deck: the deck holds the lamp"), Support.Bearing[1].HeldMass, 1.0);
	}
	return true;
}
#endif
