#include "Core/Swarm/McpSwarm.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimBlueprint.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/Selection.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Model.h"
#include "Safety/McpSafeOperationsDeleteQuiesce.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSelectionTest, "EngineWire.PathGate.Selection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateSelection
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

AStaticMeshActor* Spawn(UWorld& World, const TCHAR* Name)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.PersistentLevel, AStaticMeshActor::StaticClass(), Name);
	Params.ObjectFlags = RF_Transient;
	return World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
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

// A BSP surface added to Model and marked selected, as a click on a brush face marks one, with the point and vector the
// level exporter reads of it; taken out again when the test is done with it.
struct FSelectedSurface
{
	explicit FSelectedSurface(UModel& InModel)
		: Model(InModel)
	{
		Point = Model.Points.AddZeroed();
		Vector = Model.Vectors.AddZeroed();
		Index = Model.Surfs.AddZeroed();
		FBspSurf& Surf = Model.Surfs[Index];
		Surf.Material = UMaterial::GetDefaultMaterial(MD_Surface);
		Surf.pBase = Point;
		Surf.vNormal = Vector;
		Surf.vTextureU = Vector;
		Surf.vTextureV = Vector;
		Surf.PolyFlags = PF_Selected;
	}

	~FSelectedSurface()
	{
		Model.Surfs.RemoveAt(Index);
		Model.Vectors.RemoveAt(Vector);
		Model.Points.RemoveAt(Point);
	}

	FSelectedSurface(const FSelectedSurface&) = delete;
	FSelectedSurface& operator=(const FSelectedSurface&) = delete;

	bool IsSelected() const { return (Model.Surfs[Index].PolyFlags & PF_Selected) != 0; }

	UModel& Model;
	int32 Point = INDEX_NONE;
	int32 Vector = INDEX_NONE;
	int32 Index = INDEX_NONE;
};
} // namespace McpPathGateSelection

// What a caller held to paths leaves of the selection outside them. Team A deletes an actor of its own, and the swarm's
// copy of it (McpSwarm::CopyText, taken on every delete a caller makes) puts the whole selection back: Team B's selected
// actor and its selected part stay selected, a BSP surface selected in a level outside Team A's paths stays selected and
// that level's model is not modified (nor recorded in Team A's undo step), and Team A's own selection comes back too.
// The copy holds Team A's actor alone and no surface, though one is selected in the copied level. A delete's quiesce
// (McpQuiesceAnimBlueprintBeforeDelete, the folder and cluster deletes' own) lets go of Team A's selection only: Team B's
// selected actor and the surface outside Team A's paths stay selected.
bool FMcpPathGateSelectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSelection;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!GEditor || !Open || !Open->PersistentLevel || !Open->PersistentLevel->Model || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No level open in the editor, or Play runs; the selection cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_SelectionOurs"));
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_SelectionTheirs"));
	if (!TestTrue(TEXT("a level of each team's"), Ours && Theirs && Ours->PersistentLevel->Model))
	{
		return false;
	}
	AStaticMeshActor* Copied = Spawn(*Ours, TEXT("SelectionCopied"));
	AStaticMeshActor* Mine = Spawn(*Ours, TEXT("SelectionMine"));
	AStaticMeshActor* Other = Spawn(*Theirs, TEXT("SelectionOther"));
	UStaticMeshComponent* OtherPart = Other ? Other->GetStaticMeshComponent() : nullptr;
	USelection* Actors = GEditor->GetSelectedActors();
	USelection* Components = GEditor->GetSelectedComponents();
	if (!TestTrue(TEXT("an actor of each team's"), Copied && Mine && OtherPart && Actors && Components))
	{
		return false;
	}
	const TArray<AActor*> Before = Selection();
	TArray<UActorComponent*> PartsBefore;
	Components->GetSelectedObjects<UActorComponent>(PartsBefore);
	Select({Mine, Other});
	GEditor->SelectComponent(OtherPart, true, false, true);
	const bool bPartSelected = Components->IsSelected(OtherPart);
	if (!bPartSelected)
	{
		AddWarning(TEXT("The editor took no component selection here; the part of Team B's actor is proven where it does."));
	}
	{
		// The level open in the editor lies outside Team A's paths (another team's, say).
		FSelectedSurface OpenSurface(*Open->PersistentLevel->Model);
		FSelectedSurface CopiedSurface(*Ours->PersistentLevel->Model);
		UModel* OpenModel = Open->PersistentLevel->Model;
		int32 Touched = 0;
		const FDelegateHandle Listen = FCoreUObjectDelegates::OnObjectModified.AddLambda([&Touched, OpenModel](UObject* Object)
		{
			Touched += Object == OpenModel ? 1 : 0;
		});
		FString Copy;
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
			Copy = McpSwarm::CopyText(*Copied);
		}
		FCoreUObjectDelegates::OnObjectModified.Remove(Listen);
		TestTrue(TEXT("the copy holds Team A's actor"), Copy.Contains(TEXT("Begin Actor")) && Copy.Contains(Copied->GetName()));
		TestFalse(TEXT("and no other selected actor"), Copy.Contains(Mine->GetName()) || Copy.Contains(Other->GetName()));
		TestFalse(TEXT("nor a selected surface, which a paste would lay on every surface selected then"), Copy.Contains(TEXT("TEXTURE=")));
		TestTrue(TEXT("a surface selected in a level outside Team A's paths stays selected"), OpenSurface.IsSelected());
		TestEqual(TEXT("and that level's model is not modified, nor put in Team A's undo step"), Touched, 0);
		TestTrue(TEXT("the copied level's own selected surface stays selected"), CopiedSurface.IsSelected());
		TestTrue(TEXT("Team B's selected actor stays selected"), Actors->IsSelected(Other));
		TestTrue(TEXT("Team A's own selection comes back as it was"), Actors->IsSelected(Mine) && !Actors->IsSelected(Copied));
		if (bPartSelected)
		{
			TestTrue(TEXT("the selected part of Team B's actor stays selected"), Components->IsSelected(OtherPart));
		}

		UAnimBlueprint* Doomed = NewObject<UAnimBlueprint>(GetTransientPackage(), NAME_None, RF_Transient);
		Select({Mine, Other});
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
			McpSafeOperations::McpQuiesceAnimBlueprintBeforeDelete(Doomed);
		}
		TestTrue(TEXT("a delete's quiesce leaves Team B's selected actor selected"), Actors->IsSelected(Other));
		TestTrue(TEXT("and the surface selected outside Team A's paths"), OpenSurface.IsSelected());
		TestFalse(TEXT("while it lets go of Team A's own"), Actors->IsSelected(Mine));
	}
	Select(Before);
	GEditor->SelectComponent(OtherPart, false, false, true);
	for (UActorComponent* Part : PartsBefore)
	{
		GEditor->SelectComponent(Part, true, false, true);
	}
	Ours->DestroyWorld(false);
	Theirs->DestroyWorld(false);
	return true;
}
#endif
