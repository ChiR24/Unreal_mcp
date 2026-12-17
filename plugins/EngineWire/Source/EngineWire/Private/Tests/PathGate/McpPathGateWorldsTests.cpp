#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Inspect/McpInspectShared.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateWorldsTest, "EngineWire.PathGate.Worlds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateWorlds
{
// A level of Folder's team: a world of its own in a package there, never saved and never the editor's.
UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	Package->SetFlags(RF_Transient);
	return UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true);
}

AActor* Spawn(UWorld& World, const TCHAR* Name)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.PersistentLevel, AActor::StaticClass(), Name);
	Params.ObjectFlags = RF_Transient;
	return World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
}

TArray<AActor*> Selection()
{
	TArray<AActor*> Out;
	GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Out);
	return Out;
}

void Select(const TArray<AActor*>& Actors)
{
	GEditor->SelectNone(false, false, false);
	for (AActor* Actor : Actors)
	{
		GEditor->SelectActor(Actor, true, false, true);
	}
}

// get_editor_focus as Caller gets it: the reply, captured instead of sent.
FMcpCapturedResponse Focus(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TCHAR* Id)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	return McpCaptureResponse(Id, [&Bridge, Id]() { McpInspectHandlers::HandleInspectEditorFocusAction(Bridge, Id, nullptr); }, false);
}

bool ListsAsset(const FMcpCapturedResponse& Reply, const FString& Path)
{
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	return Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("openEditors"), Rows) &&
		Rows->ContainsByPredicate([&Path](const TSharedPtr<FJsonValue>& Row)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			return Row->TryGetObject(Object) && (*Object)->GetStringField(TEXT("asset")) == Path;
		});
}
} // namespace McpPathGateWorlds

// What lies beside the level a caller is given. Another team's sublevel (its own level and package, owned by the
// caller's world, as a streamed sublevel or a Level Instance is) keeps its actors out of the caller's selection,
// uncounted, and clearing the selection leaves them selected and tells the editor of the change; an unrestricted
// caller's clear leaves nothing selected. An edit in the editor that only makes assets is not refused, nor told, for
// another team's open level; one that works in the level is refused NO_WORLD. Another team's open asset editor is
// neither listed nor counted by get_editor_focus; one open on the engine's own content is listed.
bool FMcpPathGateWorldsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateWorlds;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Bridge || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem, or Play runs; the worlds cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_WorldsOurs"));
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_WorldsTheirs"));
	if (!TestNotNull(TEXT("Team A's level"), Ours) || !TestNotNull(TEXT("Team B's level"), Theirs))
	{
		return false;
	}
	AActor* Own = Spawn(*Ours, TEXT("WorldsOwnActor"));
	AActor* Other = Spawn(*Theirs, TEXT("WorldsOtherActor"));
	// Team B's level streamed into Team A's: its actors' world is Team A's, their level and package Team B's.
	Theirs->PersistentLevel->OwningWorld = Ours;
	const TArray<AActor*> Before = Selection();
	Select({Own, Other});
	if (TestTrue(TEXT("both actors are selected"), GEditor->GetSelectedActors()->IsSelected(Own) && GEditor->GetSelectedActors()->IsSelected(Other)))
	{
		TestTrue(TEXT("an unrestricted caller sees both"), McpHandlerUtils::GetSelectedActors().Contains(Other));
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		const uint32 Withheld = McpHandlerUtils::WorldsWithheld();
		const TArray<AActor*> Seen = McpHandlerUtils::GetSelectedActors();
		TestTrue(TEXT("Team A sees its own selected actor"), Seen.Contains(Own));
		TestFalse(TEXT("not Team B's, in a sublevel of Team A's world"), Seen.Contains(Other));
		TestEqual(TEXT("which reads as absent, uncounted"), McpHandlerUtils::WorldsWithheld(), Withheld);
		int32 Told = 0;
		const FDelegateHandle Listen = USelection::SelectionChangedEvent.AddLambda([&Told](UObject*) { ++Told; });
		const TArray<AActor*> Kept = McpHandlerUtils::DeselectReachableActors(true, true, false);
		USelection::SelectionChangedEvent.Remove(Listen);
		TestTrue(TEXT("clearing keeps Team B's actor selected"), Kept.Contains(Other) && GEditor->GetSelectedActors()->IsSelected(Other));
		TestFalse(TEXT("and clears Team A's"), Kept.Contains(Own) || GEditor->GetSelectedActors()->IsSelected(Own));
		TestTrue(TEXT("and tells the editor its selection changed, as the editor's own clear does"), Told > 0);
	}
	Select({Own, Other});
	TestTrue(TEXT("an unrestricted caller's clear is the editor's own: nothing stays selected"),
		McpHandlerUtils::DeselectReachableActors(false, false, false).IsEmpty() && Selection().IsEmpty());
	Select(Before);
	Theirs->PersistentLevel->OwningWorld = Theirs;
	Ours->DestroyWorld(false);
	Theirs->DestroyWorld(false);

	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		const uint32 Withheld = McpHandlerUtils::WorldsWithheld();
		const McpHandlerUtils::FEditorEdit Assets = McpHandlerUtils::EditorEdit(false, TEXT("Stop Play first."));
		TestNull(TEXT("an edit that only makes assets runs with another team's level open"), Assets.Code);
		TestEqual(TEXT("and is told nothing of it"), McpHandlerUtils::WorldsWithheld(), Withheld);
		const McpHandlerUtils::FEditorEdit Placed = McpHandlerUtils::EditorEdit(true, TEXT("Stop Play first."));
		TestEqual(TEXT("an edit in the level is refused for want of a world, not for Play"), FString(Placed.Code), FString(TEXT("NO_WORLD")));
		TestTrue(TEXT("and is told why"), McpHandlerUtils::WorldsWithheld() != Withheld && !Placed.World);
	}
	const McpHandlerUtils::FEditorEdit Owner = McpHandlerUtils::EditorEdit(true, TEXT("Stop Play first."));
	TestTrue(TEXT("an unrestricted caller's edit gets the editor world"), !Owner.Code && Owner.World == McpHandlerUtils::GetEditorWorldUnheld());

	UPhysicalMaterial* Asset = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_WorldsFocus"));
	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	// Where an asset editor cannot close again (an editor that never renders, on an engine that ends the process then),
	// none is opened, as EngineWire opens none there.
	if (!FSlateApplication::IsInitialized() || !McpHandlerUtils::CanOpenEditorWindows() || !Editors || !Editors->OpenEditorForAsset(Asset))
	{
		AddWarning(TEXT("No asset editor opens here; get_editor_focus is proven where one does."));
		return true;
	}
	const FString Path = FMcpPathGateFixture::PathOf(Asset);
	const FMcpCapturedResponse ToB = Focus(*Bridge, Fixture.B, TEXT("worlds-focus-b"));
	const FMcpCapturedResponse ToA = Focus(*Bridge, Fixture.A, TEXT("worlds-focus-a"));
	Editors->CloseAllEditorsForAsset(Asset);
	TestTrue(TEXT("Team B is told of its open asset"), ToB.bSuccess && ListsAsset(ToB, Path));
	TestTrue(TEXT("Team A is not"), ToA.bSuccess && !ListsAsset(ToA, Path));
	TestEqual(TEXT("nor counts it"), FCString::Atoi(*ToA.Message) + 1, FCString::Atoi(*ToB.Message));
	TestFalse(TEXT("nor reads its name"), ToA.Message.Contains(Asset->GetName()));

	// The engine's own content is within every caller's reach, as every held read gives it: an editor open on it is
	// Team A's to be told of. One the user had open already is left open.
	UPhysicalMaterial* EngineAsset =
		LoadObject<UPhysicalMaterial>(nullptr, TEXT("/Engine/EngineMaterials/DefaultPhysicalMaterial.DefaultPhysicalMaterial"));
	const bool bWasOpen = EngineAsset && Editors->FindEditorForAsset(EngineAsset, false);
	if (!EngineAsset || (!bWasOpen && !Editors->OpenEditorForAsset(EngineAsset)))
	{
		AddWarning(TEXT("No editor opens on the engine's default physical material here; its focus row is proven where one does."));
		return true;
	}
	const FMcpCapturedResponse EngineToA = Focus(*Bridge, Fixture.A, TEXT("worlds-focus-engine-a"));
	if (!bWasOpen)
	{
		Editors->CloseAllEditorsForAsset(EngineAsset);
	}
	TestTrue(TEXT("Team A is told of an editor open on the engine's own content"),
		EngineToA.bSuccess && ListsAsset(EngineToA, FMcpPathGateFixture::PathOf(EngineAsset)));
	return true;
}
#endif
