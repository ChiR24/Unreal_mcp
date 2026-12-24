// Copyright (c) 2025 EngineWire Contributors

#include "Testing/McpIsolatedTest.h"
#include "Crowd/McpCrowd.h"
#include "Crowd/McpSmartObjects.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Character.h"
#include "GameplayTagsManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "NavModifierComponent.h"
#include "Safety/McpSafeOperations.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdTest, "EngineWire.GameplayAI.Crowd.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCrowdTest::RunTest(const FString& Parameters)
{
	using namespace McpCrowdFlow;
	{
		// The slowest walk first: (S0, S1) walks 0 + 10 (least total, slowest 10), (S1, S0) walks 6 + 5 (slowest 6).
		FProblem P;
		P.Agents = 2;
		P.Slots = 2;
		P.Demand = {2};
		P.SlotServes = {{0}, {0}};
		P.SlotCost = {0.0, 6.0, 5.0, 10.0};
		P.HomeCost = {0.0, 0.0};
		const FPlan Plan = Solve(P);
		TestTrue(TEXT("bottleneck: complete"), Plan.bComplete);
		TestEqual(TEXT("bottleneck: agent 0 takes slot 1"), Plan.Slot[0], 1);
		TestEqual(TEXT("bottleneck: agent 1 takes slot 0"), Plan.Slot[1], 0);
		TestEqual(TEXT("bottleneck: the slowest walk is 6"), Plan.Bottleneck, 6.0, 1e-9);
		TestEqual(TEXT("bottleneck: total 11"), Plan.Total, 11.0, 1e-9);
	}
	{
		// Among plans with the least bottleneck (4: agent 2 must go home), the least total: (S0, S1) walks 1 + 2, (S1, S0) 3 + 4.
		FProblem P;
		P.Agents = 3;
		P.Slots = 2;
		P.Demand = {2};
		P.SlotServes = {{0}, {0}};
		P.SlotCost = {1.0, 3.0, 4.0, 2.0, 9.0, 9.0};
		P.HomeCost = {9.0, 9.0, 4.0};
		const FPlan Plan = Solve(P);
		TestEqual(TEXT("total: agent 0 at slot 0"), Plan.Slot[0], 0);
		TestEqual(TEXT("total: agent 1 at slot 1"), Plan.Slot[1], 1);
		TestEqual(TEXT("total: agent 2 home"), Plan.Slot[2], static_cast<int32>(INDEX_NONE));
		TestEqual(TEXT("total: bottleneck 4"), Plan.Bottleneck, 4.0, 1e-9);
		TestEqual(TEXT("total: 1 + 2 + 4"), Plan.Total, 7.0, 1e-9);
	}
	{
		// Three agents for an activity with two slots: incomplete, one short, the third agent home.
		FProblem P;
		P.Agents = 3;
		P.Slots = 2;
		P.Demand = {3};
		P.SlotServes = {{0}, {0}};
		P.SlotCost = {1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
		P.HomeCost = {0.0, 0.0, 0.0};
		const FPlan Plan = Solve(P);
		TestFalse(TEXT("short: incomplete"), Plan.bComplete);
		TestEqual(TEXT("short: one agent missing"), Plan.Short[0], 1);
		TestEqual(TEXT("short: all three placed somewhere"), Plan.Placed, 3);
	}
	{
		// A slot for two activities serves one of them: Read needs 1 and Eat 1 from slots {both} and {Eat}.
		FProblem P;
		P.Agents = 2;
		P.Slots = 2;
		P.Demand = {1, 1};
		P.SlotServes = {{0, 1}, {1}};
		P.SlotCost = {1.0, 1.0, 1.0, 1.0};
		P.HomeCost = {0.0, 0.0};
		const FPlan Plan = Solve(P);
		TestTrue(TEXT("shared slot: complete"), Plan.bComplete);
		const int32 AtBoth = Plan.Slot[0] == 0 ? 0 : 1;
		TestEqual(TEXT("shared slot: the slot for both serves Read"), Plan.Activity[AtBoth], 0);
		TestEqual(TEXT("shared slot: the other serves Eat"), Plan.Activity[1 - AtBoth], 1);
	}
	{
		// One slot two activities share seats one agent, though each of the two could take one.
		FProblem P;
		P.Agents = 2;
		P.Slots = 1;
		P.Demand = {1, 1};
		P.SlotServes = {{0, 1}};
		P.SlotCost = {1.0, 1.0};
		P.HomeCost = {0.0, 0.0};
		const FPlan Plan = Solve(P);
		TestFalse(TEXT("one seat: incomplete"), Plan.bComplete);
		TestEqual(TEXT("one seat: one agent there, one at home"), (Plan.Slot[0] == 0 ? 1 : 0) + (Plan.Slot[1] == 0 ? 1 : 0), 1);
		TestEqual(TEXT("one seat: one activity short"), Plan.Short[0] + Plan.Short[1], 1);
	}
	{
		// An agent with no way anywhere cannot be placed.
		FProblem P;
		P.Agents = 1;
		P.Slots = 1;
		P.Demand = {1};
		P.SlotServes = {{0}};
		P.SlotCost = {-1.0};
		P.HomeCost = {-1.0};
		const FPlan Plan = Solve(P);
		TestFalse(TEXT("no way: incomplete"), Plan.bComplete);
		TestEqual(TEXT("no way: nobody placed"), Plan.Placed, 0);
	}
	{
		// Periods: work 9-17 (4), lunch 12-13 (2), night 22-6 (1).
		using namespace McpCrowd;
		FSchedule S;
		const FGameplayTag Any;  // tags are not looked at by Split beyond identity
		FRow Work{Any, 9 * 60, 17 * 60, 4}, Lunch{Any, 12 * 60, 13 * 60, 2}, Night{Any, 22 * 60, 6 * 60, 1};
		S.Rows = {Work, Lunch, Night};
		Split(S);
		TestEqual(TEXT("periods: 0, 6, 9, 12, 13, 17, 22"), S.Periods.Num(), 7);
		TestEqual(TEXT("periods: six at noon"), S.MostAgents, 6);
		TestEqual(TEXT("periods: 12:30 is the lunch period"), S.Periods[PeriodAt(S, 12 * 60 + 30)].From, 12 * 60);
		TestEqual(TEXT("periods: 23:00 is the night"), S.Periods[PeriodAt(S, 23 * 60)].From, 22 * 60);
		TestTrue(TEXT("periods: the night covers 03:00"), Night.Covers(3 * 60));
		TestFalse(TEXT("periods: the night is over at 07:00"), Night.Covers(7 * 60));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdScheduleRowTest, "EngineWire.GameplayAI.Crowd.ScheduleRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The same hour twice is the whole day; a row of seconds, whose ends are the same minute, is refused and not taken for one.
bool FMcpCrowdScheduleRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayTagContainer Tags;
	UGameplayTagsManager::Get().RequestAllGameplayTags(Tags, false);
	if (Tags.IsEmpty())
	{
		AddInfo(TEXT("Not run: this project has no gameplay tag for a row's activity."));
		return true;
	}
	const auto Parsed = [&Tags](double From, double To, FString& Error)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("activity"), Tags.First().ToString());
		Row->SetNumberField(TEXT("from"), From);
		Row->SetNumberField(TEXT("to"), To);
		Row->SetNumberField(TEXT("agents"), 5);
		McpCrowd::FSchedule Out;
		return McpCrowd::ParseSchedule({MakeShared<FJsonValueObject>(Row)}, Out, Error);
	};
	FString Error;
	TestTrue(TEXT("8 to 8 is the whole day ") + Error, Parsed(8.0, 8.0, Error));
	TestTrue(TEXT("8 to 9 is an hour"), Parsed(8.0, 9.0, Error));
	TestFalse(TEXT("8 to 8.005 is 18 seconds"), Parsed(8.0, 8.005, Error));
	TestTrue(TEXT("and is told so: ") + Error, Error.Contains(TEXT("under a minute")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdHomesShortTest, "EngineWire.GameplayAI.Crowd.HomesShort",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Too few homes found round a point: the refusal states how far the bounded search looked (its last ring, 63 spacings
// of 100 cm out), not that the navmesh holds no more, which a long corridor past that ring does.
bool FMcpCrowdHomesShortTest::RunTest(const FString& Parameters)
{
	const FString Why = McpCrowd::HomesShortWhy(FVector::ZeroVector, 64, 80, 100.0);
	TestTrue(TEXT("homes: the search's reach is stated"), Why.Contains(TEXT("out to 6300 cm each way, found 64")));
	TestFalse(TEXT("homes: no capacity is claimed for the navmesh"), Why.Contains(TEXT("has room for")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdDefinitionUndoTest, "EngineWire.GameplayAI.Crowd.DefinitionUndo",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The definition place_smart_objects makes inside its undo step outlives an undo. It was left dead over its file: the same
// call was then refused, and the next undo ended the editor on the component that named it.
bool FMcpCrowdDefinitionUndoTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!FindObject<UClass>(nullptr, McpSmartObjects::DefinitionClassPath) || !World)
	{
		AddInfo(TEXT("The SmartObjects plugin is off in this project, or no level is open: nothing to check."));
		return true;
	}
	const bool bWasDirty = World->GetOutermost()->IsDirty();
	const FString Path = TEXT("/Game/McpCrowdUndo/SOD_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	AActor* Owner = World->SpawnActor<AStaticMeshActor>();
	const auto Place = [this, Owner, &Path]()
	{
		const FScopedTransaction Step(FText::FromString(TEXT("Crowd definition undo test")));
		FString Used, Error;
		UObject* Definition = McpSmartObjects::WriteDefinition(Path, {McpSmartObjects::FSlotSpec()}, FString(), Used, Error);
		const bool bPlaced = Definition && McpSmartObjects::Attach(Owner, Definition, Error);
		TestTrue(FString::Printf(TEXT("undo: the definition is written and attached (%s)"), *Error), bPlaced);
		return Definition;
	};
	const TWeakObjectPtr<UObject> First = Place();
	TestTrue(TEXT("undo: one undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("undo: the definition can still be loaded"), First.IsValid());
	TestTrue(TEXT("undo: the same call writes it again"), Place() == First.Get());
	TestTrue(TEXT("undo: and is undone too"), GEditor->UndoTransaction());
	World->EditorDestroyActor(Owner, false);
	GEditor->ResetTransaction(FText::FromString(TEXT("crowd definition undo test")));
	McpSafeOperations::McpDeleteAssetAndFile(Path);
	World->GetOutermost()->SetDirtyFlag(bWasDirty);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdSeatObstaclesTest, "EngineWire.GameplayAI.Crowd.SeatObstacles",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Each agent Blueprint keeps its own seat obstacle beside it, the size of its own capsule: two crowds of different
// agents planned on one plan Blueprint no longer share one, and no agent's obstacle is the agent itself.
bool FMcpCrowdSeatObstaclesTest::RunTest(const FString& Parameters)
{
	using namespace McpCrowd;
	const FString Villager = SeatObstaclePath(TEXT("/Game/NPC/BP_Villager.BP_Villager"));
	TestEqual(TEXT("obstacle: beside the agent"), Villager, FString(TEXT("/Game/NPC/BP_Villager_Obstacle")));
	TestEqual(TEXT("obstacle: the same agent named by its package reuses it"), SeatObstaclePath(TEXT("/Game/NPC/BP_Villager")), Villager);
	TestNotEqual(TEXT("obstacle: another agent has its own"), SeatObstaclePath(TEXT("/Game/NPC/BP_Ogre.BP_Ogre")), Villager);
	TestNotEqual(TEXT("obstacle: an agent named like a plan's obstacle is not its own obstacle"),
		SeatObstaclePath(TEXT("/Game/AI/BP_Plan_Obstacle")), FString(TEXT("/Game/AI/BP_Plan_Obstacle")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdSeatObstacleOwnTest, "EngineWire.GameplayAI.Crowd.SeatObstacleOwn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Only a Blueprint that holds nothing but a seat obstacle is reused where an agent's obstacle is kept: a project's own
// Blueprint there (a barricade with its mesh, an actor with variables or logic, a Character) is never taken over, given a
// nav modifier and saved.
bool FMcpCrowdSeatObstacleOwnTest::RunTest(const FString& Parameters)
{
	using namespace McpCrowd;
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpCrowdSeatObstacleOwn_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	const auto Make = [Package](UClass* Parent, const TCHAR* Name)
	{
		return FKismetEditorUtilities::CreateBlueprint(Parent, Package, Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	};
	UBlueprint* Obstacle = Make(AActor::StaticClass(), TEXT("BP_Guard_Obstacle"));
	UBlueprint* Barricade = Make(AActor::StaticClass(), TEXT("BP_Barricade"));
	UBlueprint* Counter = Make(AActor::StaticClass(), TEXT("BP_Counter"));
	UBlueprint* Guard = Make(ACharacter::StaticClass(), TEXT("BP_Guard"));
	UBlueprint* Modifier = Make(UNavModifierComponent::StaticClass(), TEXT("BP_GateModifier"));
	UBlueprint* Gate = Make(AActor::StaticClass(), TEXT("BP_Gate"));
	// Each Blueprint goes with its classes. The editor's component list keeps every component class it has met, and walks
	// them again on a later tick: a class kept there after its Blueprint was collected stops the editor.
	const auto Drop = [&]
	{
		for (UBlueprint* Each : {Obstacle, Barricade, Counter, Guard, Gate, Modifier})
		{
			const TArray<UObject*> Whole = {Each, Each ? Each->GeneratedClass.Get() : nullptr, Each ? Each->SkeletonGeneratedClass.Get() : nullptr};
			for (UObject* Object : Whole)
			{
				if (Object)
				{
					Object->MarkAsGarbage();
				}
			}
		}
		Package->MarkAsGarbage();
	};
	if (!TestTrue(TEXT("six Blueprints"), Obstacle && Barricade && Counter && Guard && Modifier && Modifier->GeneratedClass && Gate))
	{
		Drop();
		return false;
	}
	TestFalse(TEXT("own: no Blueprint is none"), HoldsOnlySeatObstacle(nullptr));
	TestTrue(TEXT("own: a new Actor Blueprint holds nothing yet"), HoldsOnlySeatObstacle(Obstacle));
	TestFalse(TEXT("is: a new Actor Blueprint is no seat obstacle yet (a plan may be written into it)"), IsSeatObstacle(Obstacle));
	McpAddScsNode(Obstacle->SimpleConstructionScript, UNavModifierComponent::StaticClass(), TEXT("CrowdObstacle"));
	TestTrue(TEXT("own: with its CrowdObstacle nav modifier it is a seat obstacle"), HoldsOnlySeatObstacle(Obstacle));
	TestTrue(TEXT("is: with its CrowdObstacle nav modifier it is some agent's seat obstacle, never a plan Blueprint"), IsSeatObstacle(Obstacle));

	McpAddScsNode(Barricade->SimpleConstructionScript, UNavModifierComponent::StaticClass(), TEXT("CrowdObstacle"));
	McpAddScsNode(Barricade->SimpleConstructionScript, UStaticMeshComponent::StaticClass(), TEXT("Mesh"));
	TestFalse(TEXT("own: a barricade with a mesh beside the modifier is the project's"), HoldsOnlySeatObstacle(Barricade));
	TestFalse(TEXT("is: a barricade with a mesh beside the modifier is no seat obstacle"), IsSeatObstacle(Barricade));

	FEdGraphPinType Int;
	Int.PinCategory = UEdGraphSchema_K2::PC_Int;
	FBlueprintEditorUtils::AddMemberVariable(Counter, TEXT("Seats"), Int);
	TestFalse(TEXT("own: an Actor Blueprint with a variable is the project's"), HoldsOnlySeatObstacle(Counter));
	TestFalse(TEXT("own: a Character is no seat obstacle"), HoldsOnlySeatObstacle(Guard));

	McpAddScsNode(Gate->SimpleConstructionScript, Modifier->GeneratedClass, TEXT("CrowdObstacle"));
	TestFalse(TEXT("own: a CrowdObstacle of the project's own nav modifier Blueprint is the project's"), HoldsOnlySeatObstacle(Gate));
	TestFalse(TEXT("is: nor is it a seat obstacle"), IsSeatObstacle(Gate));
	TestFalse(TEXT("is: no Blueprint is none"), IsSeatObstacle(nullptr));

	Drop();
	return true;
}
#endif
