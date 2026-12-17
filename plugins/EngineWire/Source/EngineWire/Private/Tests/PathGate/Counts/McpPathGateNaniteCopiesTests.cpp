#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateNaniteCopiesTest, "EngineWire.PathGate.NaniteCopies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateNaniteCopies
{
// A level of Folder's team, never saved, streamed into Open, holding a copy of Mesh whose one slot Override replaces.
UWorld* LevelWithCopy(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name, UWorld* Open, UStaticMesh* Mesh,
	UMaterialInterface* Override)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UWorld* World = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true) : nullptr;
	AStaticMeshActor* Copy = World ? World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity) : nullptr;
	if (!Copy)
	{
		if (World) World->DestroyWorld(false);
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	Copy->GetStaticMeshComponent()->SetStaticMesh(Mesh);
	Copy->GetStaticMeshComponent()->SetMaterial(0, Override);
	McpPathGateStreamIn(*Open, *World);
	Package->SetDirtyFlag(false);
	return World;
}
} // namespace McpPathGateNaniteCopies

// Team A's mesh has a copy in Team A's level and one in Team B's, both streamed into the open level, each overriding the
// mesh's slot with a material of Team A's that lacks the Nanite usage flag. set_nanite gives the flag to, saves and
// counts every material the mesh's copies in the caller's world draw with, so Team B's copy decided which of Team A's
// materials Team A's call flagged and how many it said it flagged. Now Team A's call reads only its own copies; the
// owner's still reads both.
bool FMcpPathGateNaniteCopiesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateNaniteCopies;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor level, or Play runs; the Nanite copies cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {FPackageName::GetLongPackagePath(Open->GetOutermost()->GetName()), Fixture.TeamA};
	UStaticMesh* Mesh = Fixture.Make<UStaticMesh>(Fixture.TeamA, TEXT("SM_NaniteCopies"));
	UMaterial* OwnOverride = Fixture.Make<UMaterial>(Fixture.TeamA, TEXT("M_NaniteOwnCopy"));
	UMaterial* TheirOverride = Fixture.Make<UMaterial>(Fixture.TeamA, TEXT("M_NaniteTheirCopy"));
	Mesh->GetStaticMaterials().Add(FStaticMaterial());
	UWorld* Ours = LevelWithCopy(Fixture, Fixture.TeamA, TEXT("L_NaniteOurs"), Open, Mesh, OwnOverride);
	UWorld* Theirs = LevelWithCopy(Fixture, Fixture.TeamB, TEXT("L_NaniteTheirs"), Open, Mesh, TheirOverride);
	if (!TestTrue(TEXT("a copy of Team A's mesh in a level of each team's"), Ours && Theirs))
	{
		for (UWorld* Level : {Ours, Theirs})
		{
			if (Level)
			{
				McpPathGateStreamOut(*Open, *Level);
				Level->DestroyWorld(false);
			}
		}
		return false;
	}

	TArray<UMaterialInterface*> Held;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Own);
		Held = McpAssetNanite::UnflaggedMaterials(Mesh);
	}
	const TArray<UMaterialInterface*> Whole = McpAssetNanite::UnflaggedMaterials(Mesh);
	TestTrue(TEXT("Team A's own copy's material is read"), Held.Contains(OwnOverride));
	TestFalse(TEXT("not the one Team B's copy draws with"), Held.Contains(TheirOverride));
	TestTrue(TEXT("the owner reads both"), Whole.Contains(OwnOverride) && Whole.Contains(TheirOverride));

	for (UWorld* Level : {Ours, Theirs})
	{
		McpPathGateStreamOut(*Open, *Level);
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
