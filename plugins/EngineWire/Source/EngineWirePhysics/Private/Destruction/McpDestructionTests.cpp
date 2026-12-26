// Copyright (c) 2025 EngineWire Contributors

#include "Testing/McpIsolatedTest.h"
#include "Destruction/McpDestruction.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_DESTRUCTION
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/Material.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GeometryCollection/Facades/CollectionAnchoringFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionClusteringUtility.h"
#include "GeometryCollection/GeometryCollectionEngineConversion.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "McpPlanarCutBridge.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDestructionReadTest, "EngineWire.Physics.Destruction",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDestructionReadTest::RunTest(const FString& Parameters)
{
	// Three metre cubes from the engine's own mesh: Base anchored, Top resting on it, Beam floating apart.
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("the engine cube loads"), Cube))
	{
		return false;
	}
	FString Reason, Code;
	UInstancedStaticMeshComponent* Instances = NewObject<UInstancedStaticMeshComponent>();
	Instances->SetStaticMesh(Cube);
	TestFalse(TEXT("instances cannot be silently collapsed to one mesh"), McpDestruction::CheckSource(*Instances, Reason, Code));
	TestEqual(TEXT("unsupported component"), Code, FString(TEXT("INVALID_ARGUMENT")));
	UStaticMeshComponent* Input = NewObject<UStaticMeshComponent>();
	Input->SetStaticMesh(NewObject<UStaticMesh>());
	TestFalse(TEXT("no editable source geometry"), McpDestruction::CheckSource(*Input, Reason, Code));
	TestEqual(TEXT("render data alone is not a source"), Code, FString(TEXT("NOT_A_STATIC_MESH")));
	{
		FMcpPathGateFixture Paths;
		UStaticMesh* Foreign = Paths.Make<UStaticMesh>(Paths.TeamB, TEXT("SM_Outside"));
		UMaterial* Override = Paths.Make<UMaterial>(Paths.TeamB, TEXT("M_Outside"));
		Input->SetStaticMesh(Foreign);
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Paths.A);
		TestFalse(TEXT("outside mesh refused before reading geometry"), McpDestruction::CheckSource(*Input, Reason, Code));
		TestEqual(TEXT("mesh path refusal"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
		Input->SetStaticMesh(Cube);
		Input->SetMaterial(0, Override);
		TestFalse(TEXT("outside material refused on allowed geometry"), McpDestruction::CheckSource(*Input, Reason, Code));
		TestEqual(TEXT("material path refusal"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
		Input->SetMaterial(0, nullptr);
		TestTrue(TEXT("engine mesh and material are allowed"), McpDestruction::CheckSource(*Input, Reason, Code));
	}
	UGeometryCollection* Asset = NewObject<UGeometryCollection>(GetTransientPackage());
	const TSharedPtr<FGeometryCollection, ESPMode::ThreadSafe> Collection = Asset->GetGeometryCollection();
	const TCHAR* Names[] = {TEXT("Base"), TEXT("Top"), TEXT("Beam")};
	const FVector Places[] = {FVector(0, 0, 50), FVector(0, 0, 150), FVector(500, 0, 500)};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FGeometryCollectionEngineConversion::AppendStaticMesh(Cube, TArray<UMaterialInterface*>{Cube->GetMaterial(0)}, FTransform(Places[Index]), Asset, false, false, false, false);
		Collection->BoneName[Index] = Names[Index];
	}
	Asset->InitializeMaterials(false);
	McpDestruction::ClusterUnderNewRoot(*Collection, TEXT("Root"));
	Chaos::Facades::FCollectionAnchoringFacade Anchoring(*Collection);
	Anchoring.AddAnchoredAttribute();
	Anchoring.SetAnchored(0, true);

	McpDestruction::FModel Model;
	FString Error;
	if (!TestTrue(TEXT("the collection reads"), McpDestruction::Read(*Asset, nullptr, 5.0, Model, Error)))
	{
		AddError(Error);
		return false;
	}
	const int32 Base = Model.Find(TEXT("Base")), Top = Model.Find(TEXT("Top")), Beam = Model.Find(TEXT("Beam"));
	TestEqual(TEXT("three pieces, the root cluster is not one"), Model.Pieces.Num(), 3);
	TestTrue(TEXT("pieces are found by name"), Base != INDEX_NONE && Top != INDEX_NONE && Beam != INDEX_NONE);
	if (Base == INDEX_NONE || Top == INDEX_NONE || Beam == INDEX_NONE)
	{
		return false;
	}
	TestEqual(TEXT("one contact: Base and Top touch, Beam touches nothing"), Model.Contacts.Num(), 1);
	TestTrue(TEXT("the shared face has an area"), Model.ContactArea.Num() == 1 && Model.ContactArea[0] > 1000.0);
	TestTrue(TEXT("Base is anchored"), Model.Pieces[Base].bAnchored);
	TestFalse(TEXT("Top is not"), Model.Pieces[Top].bAnchored);
	TestEqual(TEXT("a cubic metre at the default 2500 kg/m3"), Model.Pieces[Top].Mass, 2500.0, 1.0);

	const McpSupportGraph::FSupport Whole = McpSupportGraph::Analyse(McpDestruction::Graph(Model));
	TestTrue(TEXT("the floating beam is unsupported"), Whole.Unsupported.Num() == 1 && Whole.Unsupported[0] == Beam);
	TestTrue(TEXT("Base holds Top"), Whole.Bearing.Num() == 1 && Whole.Bearing[0].Piece == Base && FMath::IsNearlyEqual(Whole.Bearing[0].HeldMass, 2500.0, 1.0));
	const McpSupportGraph::FSupport WithoutBase = McpSupportGraph::Analyse(McpDestruction::Graph(Model, Base));
	TestTrue(TEXT("without Base, Top falls too"), WithoutBase.Unsupported.Contains(Top) && WithoutBase.Unsupported.Contains(Beam));

	const TSharedPtr<FJsonObject> Verdict = McpDestruction::Verify(Model, 5);
	TestEqual(TEXT("verify finds a problem"), Verdict->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	bool bUnsupported = false;
	for (const TSharedPtr<FJsonValue>& Problem : Verdict->GetArrayField(TEXT("problems")))
	{
		bUnsupported |= Problem->AsObject()->GetStringField(TEXT("check")) == TEXT("unsupported");
	}
	TestTrue(TEXT("and it is the unsupported beam"), bUnsupported);

	// Whole pieces work with or without the optional cutter. Keep this test on a transient collection.
	TestEqual(TEXT("cells 0 keeps the meshes whole"), McpDestruction::Cut(*Collection, 0, 40.0, 1), 0);
	IMcpPlanarCut* const Cutter = IMcpPlanarCut::Get();
	TestTrue(TEXT("the cutter remains available after its first lookup"), IMcpPlanarCut::Get() == Cutter);
	FString Expected;
	FParse::Value(FCommandLine::Get(), TEXT("EngineWireExpectPlanarCut="), Expected);
	const bool bShouldCut = Expected == TEXT("on") || (Expected != TEXT("off") && MCP_HAS_PLANARCUT_API && FModuleManager::Get().IsModuleLoaded(TEXT("PlanarCut")));
	TestEqual(TEXT("the host has the expected cutter"), Cutter != nullptr, bShouldCut);
	const int32 Before = Collection->Transform.Num();
	const int32 Made = McpDestruction::Cut(*Collection, 2, 40.0, 1);
	if (bShouldCut)
	{
		TestTrue(TEXT("the internal cutter fractures the cubes"), Made > 0);
	}
	else
	{
		TestEqual(TEXT("without PlanarCut no cells are reported"), Made, 0);
		TestEqual(TEXT("the collection is unchanged"), Collection->Transform.Num(), Before);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDestructionUndoTest, "EngineWire.Physics.DestructionUndo",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// make_destructible undone: the meshes it took stand again, and the collection it made and saved is whole. Recorded in the
// step, it was left dead over its file.
bool FMcpDestructionUndoTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestTrue(TEXT("undo: a subsystem, a level and a cube"), Bridge && World && Cube))
	{
		return false;
	}
	const bool bWasDirty = World->GetOutermost()->IsDirty();
	const FString Name = TEXT("GC_McpUndo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), Path = TEXT("/Game/McpDestructionUndo/") + Name;
	const TArray<FString> Labels = {Name + TEXT("_Base"), Name + TEXT("_Top")};
	TArray<TSharedPtr<FJsonValue>> Asked;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		AStaticMeshActor* Piece = World->SpawnActor<AStaticMeshActor>(FVector(0.0, 0.0, 50.0 + 100.0 * Index), FRotator::ZeroRotator);
		if (!TestNotNull(TEXT("a source actor was placed"), Piece))
		{
			if (Index > 0)
			{
				if (AActor* First = FindActorByNameInWorldForMcp(World, Labels[0], true)) World->EditorDestroyActor(First, false);
			}
			World->GetOutermost()->SetDirtyFlag(bWasDirty);
			return false;
		}
		Piece->GetStaticMeshComponent()->SetStaticMesh(Cube);
		Piece->SetActorLabel(Labels[Index]);
		Asked.Add(MakeShared<FJsonValueString>(Labels[Index]));
	}
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetArrayField(TEXT("actorNames"), Asked);
	Payload->SetStringField(TEXT("path"), TEXT("/Game/McpDestructionUndo"));
	Payload->SetStringField(TEXT("name"), Name);
	Payload->SetNumberField(TEXT("cells"), 0);
	Payload->SetStringField(TEXT("anchor"), TEXT("none"));
	const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("destruction-undo"), [&]() { McpDestruction::HandleMakeDestructible(*Bridge, TEXT("destruction-undo"), Payload, nullptr); }, false);
	const auto Standing = [World, &Labels]() { return (FindActorByNameInWorldForMcp(World, Labels[0], true) ? 1 : 0) + (FindActorByNameInWorldForMcp(World, Labels[1], true) ? 1 : 0); };
	if (TestTrue(FString::Printf(TEXT("undo: the structure is made (%s)"), *Reply.Message), Reply.bSuccess))
	{
		const TWeakObjectPtr<UGeometryCollection> Asset = FindObject<UGeometryCollection>(nullptr, *(Path + TEXT(".") + Name));
		TestEqual(TEXT("undo: the meshes are taken"), Standing(), 0);
		TestTrue(TEXT("undo: one undo"), GEditor->UndoTransaction());
		TestEqual(TEXT("undo: the meshes stand again"), Standing(), 2);
		TestTrue(TEXT("undo: the collection is whole"), Asset.IsValid() && Asset->GetGeometryCollection() && Asset->GetGeometryCollection()->Transform.Num() >= 2);
	}
	for (const FString& Label : Labels)
	{
		if (AActor* Piece = FindActorByNameInWorldForMcp(World, Label, true))
		{
			World->EditorDestroyActor(Piece, false);
		}
	}
	GEditor->ResetTransaction(FText::FromString(TEXT("destruction undo test")));
	McpSafeOperations::McpDeleteAssetAndFile(Path);
	World->GetOutermost()->SetDirtyFlag(bWasDirty);
	return true;
}
#endif
