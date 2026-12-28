#include "Tests/PathGate/Reach/McpPathGateScsReach.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateScsBatchTest, "EngineWire.PathGate.ScsBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A held caller's batch reaches another team's copy by no order of its writes. One edit that sets a value twice (a
// location and RelativeLocation) changes it once: a copy moved by hand to the first value keeps it, where the second
// write took the first one's for the default the copy follows. Two edits of one component are two edits whatever name
// each uses for it. A component the batch adds under a name in use gets a free one beside it, and an edit by that name is
// an edit of the new component, which every copy follows: refused before anything changes where the batch says so, and by
// itself, the rest of the batch applied, where only the add before it does. A Blueprint's placed copy counts as a user of
// it even where nothing but its class names the Blueprint, so its delete is refused for a copy in another team's level.
bool FMcpPathGateScsBatchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateScsReach;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the editor subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	UBlueprint* Blueprint = MakeBlueprint(Fixture, TEXT("BP_ScsBatch") + Fixture.Root.Right(8), {TEXT("Part")}, nullptr, ACharacter::StaticClass());
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_ScsBatchOurs"));
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_ScsBatchTheirs"));
	if (!TestTrue(TEXT("a character Blueprint of Team A's and a level of each team's"), Blueprint && Ours && Theirs))
	{
		for (UWorld* World : {Ours, Theirs})
		{
			if (World) { World->DestroyWorld(false); }
		}
		return false;
	}
	UClass* const Class = Blueprint->GeneratedClass;
	Place(*Ours, Class, TEXT("ScsBatchOwn"));
	Place(*Theirs, Class, TEXT("ScsBatchOther"));
	const FString Path = FMcpPathGateFixture::PathOf(Blueprint);
	const auto RunBatch = [&](const TArray<TSharedPtr<FJsonObject>>& Ops) { return RunWatched(*Bridge, Fixture.A, Batch(Path, Ops)); };
	const auto At = [](const double X) { return Fields(TEXT("x"), X, TEXT("y"), 0.0, TEXT("z"), 0.0); };
	const auto IsAt = [](const USceneComponent* Part, const double X) { return Part && Part->GetRelativeLocation().Equals(FVector(X, 0.0, 0.0)); };
	const auto MoveTo = [&At](const TCHAR* Component, const double X)
	{
		const TSharedPtr<FJsonObject> Move = Op(TEXT("modify_component"), Component);
		Move->SetObjectField(TEXT("location"), At(X));
		return Move;
	};
	const auto AddNamed = [](const TCHAR* Component, const FString& Mesh)
	{
		const TSharedPtr<FJsonObject> Add = Op(TEXT("add_component"), Component);
		Add->SetStringField(TEXT("componentClass"), TEXT("StaticMeshComponent"));
		if (!Mesh.IsEmpty()) { Add->SetStringField(TEXT("meshPath"), Mesh); }
		return Add;
	};
	const auto RefusedFirst = [this](const TCHAR* What, const FMcpCapturedResponse& Reply)
	{
		TestEqual(FString(What) + TEXT(" is refused"), Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
		TestFalse(FString(What) + TEXT(" before anything changed, not taken back after"), Reply.Message.StartsWith(TEXT("This call changed")));
	};

	// One edit sets the part's place twice; Team B's copy was moved by hand to the first of the two.
	if (USceneComponent* HandMoved = PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("Part"))) { HandMoved->SetRelativeLocation(FVector(500.0, 0.0, 0.0)); }
	const TSharedPtr<FJsonObject> Twice = MoveTo(TEXT("Part"), 500.0);
	const TSharedPtr<FJsonObject> Bag = MakeShared<FJsonObject>();
	Bag->SetObjectField(TEXT("RelativeLocation"), At(600.0));
	Twice->SetObjectField(TEXT("properties"), Bag);
	const FMcpCapturedResponse Moved = RunBatch({Twice});
	TestTrue(FString::Printf(TEXT("one edit setting a place twice goes through for Team A (%s)"), *Moved.Message), Moved.bSuccess);
	TestTrue(TEXT("Team B's copy keeps the place it was moved to"), IsAt(PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("Part")), 500.0));
	TestTrue(TEXT("Team A's copy takes the second"), IsAt(PartOf<USceneComponent>(CopyIn(Ours, Class), TEXT("Part")), 600.0));

	// The character's mesh goes by the variable's name and by the component's own.
	if (USceneComponent* HandMoved = PartOf<USkeletalMeshComponent>(CopyIn(Theirs, Class), TEXT("CharacterMesh0"))) { HandMoved->SetRelativeLocation(FVector(500.0, 0.0, 0.0)); }
	RefusedFirst(TEXT("a batch moving one component by its two names"), RunBatch({MoveTo(TEXT("Mesh"), 500.0), MoveTo(TEXT("CharacterMesh0"), 600.0)}));
	TestTrue(TEXT("the Blueprint's mesh stays where it was"), IsAt(Class->GetDefaultObject<ACharacter>()->GetMesh(), 0.0));
	TestTrue(TEXT("and Team B's copy's where it was put"), IsAt(PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("CharacterMesh0")), 500.0));

	// A component added as "Mesh", a name in use, is Mesh_1: an edit by that name places it in every copy.
	RefusedFirst(TEXT("a batch moving the component it adds under a taken name"), RunBatch({AddNamed(TEXT("Mesh"), FString()), MoveTo(TEXT("Mesh_1"), 25.0)}));
	TestNull(TEXT("and nothing is added"), Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Mesh_1")));
	const FString MeshPath = Fixture.Make<UStaticMesh>(Fixture.TeamA, TEXT("SM_ScsBatchBody"))->GetPathName();
	const FMcpCapturedResponse Added = RunBatch({AddNamed(TEXT("Mesh"), FString()), AddNamed(TEXT("Mesh_1"), MeshPath)});
	TestTrue(FString::Printf(TEXT("a second add that finds the first's component answers for the rest (%s)"), *Added.Message), Added.bSuccess);
	const TArray<TSharedPtr<FJsonValue>>* Done = nullptr;
	const TSharedPtr<FJsonObject> Second = Added.Result.IsValid() && Added.Result->TryGetArrayField(TEXT("operations"), Done) && Done->Num() == 2 ? (*Done)[1]->AsObject() : nullptr;
	FString Why;
	TestTrue(TEXT("and is refused itself, for the copies outside"), Second.IsValid() && !Second->GetBoolField(TEXT("success")) &&
		Second->TryGetStringField(TEXT("warning"), Why) && Why == McpPropertyCdoComponents::OutsidePlacedCopiesRefusal);
	const UStaticMeshComponent* TheirBody = PartOf<UStaticMeshComponent>(CopyIn(Theirs, Class), TEXT("Mesh_1"));
	TestTrue(TEXT("Team B's copy has the added component, with no mesh written to it"), TheirBody && !TheirBody->GetStaticMesh());

	// The copy in Team B's level, never saved, names the Blueprint by its class alone.
	// A delete before may have sent the engine back to its old search for users, which sees no copy of a class.
	const FString TheirLevel = FMcpPathGateFixture::PathOf(Theirs);
	if (IConsoleVariable* OldWay = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.UseLegacyGetReferencersForDeletion"))) { OldWay->Set(1, ECVF_SetByCode); }
	TestTrue(TEXT("the placed copy's level uses the Blueprint"), McpOutsideReferencers(Path, {Path}).Contains(TheirLevel));
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("so Team A never deletes it"), McpUsedOutsideCaller(McpOutsideReferencers(Path, {Path})));
	}
	Ours->DestroyWorld(false);
	Theirs->DestroyWorld(false);
	return true;
}
#endif
