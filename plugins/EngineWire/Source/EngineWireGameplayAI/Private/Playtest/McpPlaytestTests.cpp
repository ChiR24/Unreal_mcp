// Copyright (c) 2025 EngineWire Contributors

#include "Playtest/McpPlaytest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/TargetPoint.h"
#include "Engine/TriggerBox.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlaytestTest, "EngineWire.GameplayAI.Playtest.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPlaytestTest::RunTest(const FString& Parameters)
{
	using namespace McpPlaytest;
	FOptions Options;
	TestEqual(TEXT("cell: floors each axis"), CellKey(FVector(-1.0, 199.0, 49.0), Options), FIntVector(-1, 1, 0));
	TestEqual(TEXT("cell: z in its own step"), CellKey(FVector(0.0, 0.0, 50.0), Options), FIntVector(0, 0, 1));
	// A chain of three cells: the actions from the start are the parents' in order.
	TArray<FCell> Cells;
	Cells.AddDefaulted(3);
	Cells[1].Parent = 0;
	Cells[1].Actions = {FAction{1, false, 0.5}, FAction{2, true, 0.25}};
	Cells[2].Parent = 1;
	Cells[2].Actions = {FAction{3, false, 1.0}};
	const TArray<FAction> Path = PathTo(Cells, 2);
	TestEqual(TEXT("path: three actions"), Path.Num(), 3);
	TestTrue(TEXT("path: in order"), Path.Num() == 3 && Path[0].Way == 1 && Path[1].Way == 2 && Path[2].Way == 3);
	// A cell picked often is picked less: weights 1/sqrt(1 + chosen) + 0.5/sqrt(1 + seen).
	Cells[0].Chosen = 99;
	Cells[0].Seen = 99;
	FRandomStream Random(7);
	int32 Fresh = 0;
	for (int32 Draw = 0; Draw < 3000; ++Draw)
	{
		Fresh += Pick(Cells, Random) != 0;
	}
	// Cell 0 weighs 0.15, the others 1.5 each: about 95 in 100 draws go to them.
	TestTrue(FString::Printf(TEXT("pick: fresh cells drawn %d of 3000"), Fresh), Fresh > 2700 && Fresh < 2950);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlaytestStandHeightTest, "EngineWire.GameplayAI.Playtest.StandHeight",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A from or goal actor with nothing that collides (a Target Point) is stood at its own height, not at the empty
// bounding box's 0; an actor that collides (a Trigger Box, 40 cm half height) is stood on its top.
bool FMcpPlaytestStandHeightTest::RunTest(const FString& Parameters)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!TestNotNull(TEXT("an editor world"), World))
	{
		return false;
	}
	ATargetPoint* Marker = World->SpawnActor<ATargetPoint>(FVector(5.0e6, 5.0e6, 300.0), FRotator::ZeroRotator);
	ATriggerBox* Ledge = World->SpawnActor<ATriggerBox>(FVector(5.0e6, 5.0e6 + 500.0, 300.0), FRotator::ZeroRotator);
	if (TestNotNull(TEXT("a target point"), Marker) && TestNotNull(TEXT("a trigger box"), Ledge))
	{
		TestEqual(TEXT("nothing collides: its own height"), McpPlaytest::StandHeight(*Marker), 300.0, 1.0);
		TestEqual(TEXT("a colliding box: its top"), McpPlaytest::StandHeight(*Ledge), 340.0, 1.0);
	}
	for (AActor* Each : {static_cast<AActor*>(Marker), static_cast<AActor*>(Ledge)})
	{
		if (Each)
		{
			World->EditorDestroyActor(Each, true);
		}
	}
	return true;
}
#endif
