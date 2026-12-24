// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowd.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "GameFramework/Character.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "NavAreas/NavArea_Null.h"
#include "NavModifierComponent.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

namespace
{
UNavModifierComponent* CrowdObstacleOf(const UBlueprint* Blueprint)
{
	USCS_Node* Node = Blueprint && Blueprint->SimpleConstructionScript ? FindScsNodeByName(Blueprint->SimpleConstructionScript, TEXT("CrowdObstacle")) : nullptr;
	return Node ? Cast<UNavModifierComponent>(Node->ComponentTemplate) : nullptr;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCrowdSeatObstacleStoredTest, "EngineWire.GameplayAI.Crowd.SeatObstacleStored",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The obstacle an agent is given is the one on disk, which a packaged game loads: one that only the editor holds, or
// holds with unsaved edits, is saved even when its size already fits. Putting it back undoes what the call wrote and
// says what could not be undone.
bool FMcpCrowdSeatObstacleStoredTest::RunTest(const FString& Parameters)
{
	using namespace McpCrowd;
	const FString AgentPath = FString::Printf(TEXT("/Game/McpCrowdObstacle_%s/BP_Walker"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString Path = SeatObstaclePath(AgentPath);
	UBlueprint* Agent = FKismetEditorUtilities::CreateBlueprint(ACharacter::StaticClass(), CreatePackage(*AgentPath), TEXT("BP_Walker"), BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	UCapsuleComponent* Capsule = Agent && Agent->GeneratedClass ? Cast<ACharacter>(Agent->GeneratedClass->GetDefaultObject())->GetCapsuleComponent() : nullptr;
	FString Error;
	FSeatObstacleBefore Made;
	UBlueprint* Obstacle = Capsule ? SeatObstacleBlueprint(Agent, Error, &Made) : nullptr;
	const UNavModifierComponent* Modifier = CrowdObstacleOf(Obstacle);
	if (!TestNotNull(TEXT("a walker's obstacle"), Modifier))
	{
		AddError(Error);
		return false;
	}
	const auto OnDisk = [&Path]() { return McpSafeOperations::McpPackageHasBackingFile(Path); };
	const FVector Walker = Modifier->FailsafeExtent;
	TestTrue(TEXT("made: a new asset, saved"), Made.bMade && OnDisk());

	const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
	TestTrue(TEXT("its file is lost"), IFileManager::Get().Delete(*File) && !OnDisk());
	FSeatObstacleBefore Lost;
	TestTrue(TEXT("lost: the same obstacle again"), SeatObstacleBlueprint(Agent, Error, &Lost) == Obstacle);
	TestTrue(TEXT("lost: its file is written again"), OnDisk());
	TestFalse(TEXT("lost: nothing of it changed, so nothing to put back"), Lost.bMade || Lost.bChanged);

	Obstacle->GetOutermost()->SetDirtyFlag(true);
	TestTrue(TEXT("unsaved: the same obstacle again"), SeatObstacleBlueprint(Agent, Error) == Obstacle);
	TestFalse(TEXT("unsaved: it is saved"), Obstacle->GetOutermost()->IsDirty());

	Capsule->SetCapsuleSize(60.0f, 120.0f);
	FSeatObstacleBefore Grown;
	TestTrue(TEXT("grown: the same obstacle again"), SeatObstacleBlueprint(Agent, Error, &Grown) == Obstacle);
	TestTrue(TEXT("grown: the new size"), Grown.bChanged && CrowdObstacleOf(Obstacle)->FailsafeExtent.Equals(FVector(60.0, 60.0, 120.0)));
	TestEqual(TEXT("grown: put back whole"), PutBackSeatObstacle(Grown), FString());
	TestTrue(TEXT("grown: the walker's size again, saved"), CrowdObstacleOf(Obstacle)->FailsafeExtent.Equals(Walker) && !Obstacle->GetOutermost()->IsDirty());

	// A package under /Temp is never saved: it stands for a file that cannot be written.
	UPackage* Scratch = CreatePackage(*FString::Printf(TEXT("/Temp/McpCrowdObstacle_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	UBlueprint* Locked = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Scratch, TEXT("BP_Locked_Obstacle"), BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	McpAddScsNode(Locked->SimpleConstructionScript, UNavModifierComponent::StaticClass(), TEXT("CrowdObstacle"));
	FSeatObstacleBefore Unwritable;
	Unwritable.Obstacle = Locked;
	Unwritable.bChanged = Unwritable.bHadModifier = true;
	Unwritable.Extent = Walker;
	Unwritable.Area = UNavArea_Null::StaticClass();
	TestTrue(TEXT("unwritable: the refusal can name what was not saved"), PutBackSeatObstacle(Unwritable).Contains(Locked->GetPathName()));
	TestTrue(TEXT("unwritable: the editor holds the earlier size"), CrowdObstacleOf(Locked)->FailsafeExtent.Equals(Walker));
	McpLetGoBlueprint(Locked);
	Scratch->MarkAsGarbage();

	TestEqual(TEXT("made: put back whole"), PutBackSeatObstacle(Made), FString());
	TestFalse(TEXT("made: the call's own obstacle is gone"), OnDisk());
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(File), false, true);
	Agent->GetOutermost()->SetDirtyFlag(false);
	McpLetGoBlueprint(Agent);
	return true;
}
#endif
