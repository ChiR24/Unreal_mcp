// Copyright (c) 2025 EngineWire Contributors

#include "Cloth/McpCloth.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_CLOTH_ASSET
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Generators/RectangleMeshGenerator.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ReferenceSkeleton.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpClothTest, "EngineWire.Physics.Cloth", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 100 cm panel of 10 by 10 quads hanging in the XZ plane, its top (or left side) PinPercent pinned, as the solver would be fed it.
struct FClothPanel
{
	TSharedPtr<FManagedArrayCollection> Collection;
	TUniquePtr<FChaosClothSimulationModel> Model;
	int32 Pinned = 0;
};

FClothPanel ClothPanel(double PinPercent, bool bPinLeft = false)
{
	UE::Geometry::FRectangleMeshGenerator Rectangle;
	Rectangle.Origin = FVector3d(0.0, 0.0, 50.0);
	Rectangle.Normal = FVector3f(0.f, -1.f, 0.f);
	Rectangle.IndicesMap = UE::Geometry::FIndex2i(0, 2);
	Rectangle.Width = Rectangle.Height = 100.0;
	Rectangle.WidthVertexCount = Rectangle.HeightVertexCount = 11;
	const UE::Geometry::FDynamicMesh3 Surface(&Rectangle.Generate());
	FClothPanel Out;
	const TSharedRef<FManagedArrayCollection> Made = McpCloth::MakeCollection(Surface, FString(), PinPercent, bPinLeft, 100.0, Out.Pinned);
	FReferenceSkeleton Skeleton;
	FReferenceSkeletonModifier(Skeleton, nullptr).Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
	Out.Model = MakeUnique<FChaosClothSimulationModel>(TArray<TSharedRef<const FManagedArrayCollection>>{Made}, Skeleton);
	Out.Collection = Made;
	return Out;
}

TSharedPtr<FJsonObject> ClothVerify(const FClothPanel& Panel)
{
	return McpCloth::Verify(TEXT("Test"), {Panel.Collection.ToSharedRef()}, *Panel.Model, 20.0, true);
}

FString ClothChecks(const TSharedPtr<FJsonObject>& Verdict, const TCHAR* Field)
{
	FString Out;
	for (const TSharedPtr<FJsonValue>& Row : Verdict->GetArrayField(Field))
	{
		Out += Row->AsObject()->GetStringField(TEXT("check")) + TEXT(" ");
	}
	return Out.TrimEnd();
}
} // namespace

bool FMcpClothTest::RunTest(const FString& Parameters)
{
	const FClothPanel Hanging = ClothPanel(2.0);
	TestEqual(TEXT("the top row of eleven is pinned"), Hanging.Pinned, 11);
	const TSharedPtr<FJsonObject> Sound = ClothVerify(Hanging);
	TestEqual(TEXT("a hanging panel is sound"), Sound->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("with nothing to note"), ClothChecks(Sound, TEXT("notes")), FString());
	const TSharedPtr<FJsonObject> Row = Sound->GetArrayField(TEXT("rows"))[0]->AsObject();
	TestEqual(TEXT("121 sim vertices"), static_cast<int32>(Row->GetNumberField(TEXT("vertices"))), 121);
	TestEqual(TEXT("200 triangles"), static_cast<int32>(Row->GetNumberField(TEXT("triangles"))), 200);
	TestEqual(TEXT("the solver holds the eleven"), static_cast<int32>(Row->GetNumberField(TEXT("kinematicVertices"))), 11);
	TestEqual(TEXT("a square metre of cloth"), Row->GetNumberField(TEXT("areaCm2")), 10000.0, 0.5);
	TestTrue(TEXT("tethers hold the rest"), Row->GetNumberField(TEXT("tethers")) >= 110.0);

	TestEqual(TEXT("a flag pins its left column of eleven"), ClothPanel(2.0, true).Pinned, 11);
	TestEqual(TEXT("nothing pinned: unpinned"), ClothChecks(ClothVerify(ClothPanel(0.0)), TEXT("notes")), FString(TEXT("unpinned")));
	TestEqual(TEXT("everything pinned: frozen"), ClothChecks(ClothVerify(ClothPanel(100.0)), TEXT("problems")), FString(TEXT("frozen")));

	FClothPanel Broken = ClothPanel(2.0);
	FChaosClothSimulationLodModel& Lod = Broken.Model->ClothSimulationLodModels[0];
	Lod.Positions[60].X = std::numeric_limits<float>::quiet_NaN();
	Lod.Indices[1] = Lod.Indices[0];
	Lod.Positions[Lod.Indices[5]] = Lod.Positions[Lod.Indices[3]];  // the second triangle's corners coincide
	const FString Problems = ClothChecks(ClothVerify(Broken), TEXT("problems"));
	TestTrue(TEXT("a NaN is non-finite"), Problems.Contains(TEXT("non_finite")));
	TestTrue(TEXT("a repeated corner is a bad index"), Problems.Contains(TEXT("bad_index")));
	TestTrue(TEXT("a collapsed triangle is degenerate"), Problems.Contains(TEXT("degenerate")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpClothUndoTest, "EngineWire.Physics.ClothUndo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A cloth made, saved and placed, by hand and by a Dataflow graph, then undone: the actor goes, the asset is whole. Recorded
// in the step, it was left dead over its file.
bool FMcpClothUndoTest::RunTest(const FString& Parameters)
{
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!TestTrue(TEXT("undo: a subsystem and a level"), Bridge && World))
	{
		return false;
	}
	const bool bWasDirty = World->GetOutermost()->IsDirty();
	for (const bool bGraph : {false, true})
	{
		const FString Name = TEXT("McpUndo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), Path = TEXT("/Game/McpClothUndo/CA_") + Name;
		const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("path"), TEXT("/Game/McpClothUndo"));
		Payload->SetStringField(TEXT("name"), TEXT("CA_") + Name);
		Payload->SetStringField(TEXT("actorName"), Name);
		Payload->SetNumberField(TEXT("resolution"), 6);
		if (bGraph)
		{
			Payload->SetStringField(TEXT("staticMeshPath"), TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		}
		const FString Id = TEXT("cloth-undo");
		const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]()
		{
			bGraph ? McpCloth::HandleMakeClothDataflow(*Bridge, Id, Payload, nullptr) : McpCloth::HandleMakeClothAsset(*Bridge, Id, Payload, nullptr);
		}, false);
		if (TestTrue(FString::Printf(TEXT("undo: a cloth is made (%s)"), *Reply.Message), Reply.bSuccess))
		{
			const TWeakObjectPtr<UObject> Asset = FindObject<UObject>(nullptr, *(Path + TEXT(".CA_") + Name));
			TestTrue(TEXT("undo: and placed"), Asset.IsValid() && FindActorByNameInWorldForMcp(World, Name, true));
			TestTrue(TEXT("undo: one undo"), GEditor->UndoTransaction());
			TestNull(TEXT("undo: the actor is gone"), FindActorByNameInWorldForMcp(World, Name, true));
			TestTrue(TEXT("undo: the cloth asset is whole"), Asset.IsValid());
		}
		GEditor->ResetTransaction(FText::FromString(TEXT("cloth undo test")));
		McpSafeOperations::McpDeleteAssetAndFile(Path);
		if (bGraph)
		{
			McpSafeOperations::McpDeleteAssetAndFile(TEXT("/Game/McpClothUndo/DF_") + Name);
		}
	}
	World->GetOutermost()->SetDirtyFlag(bWasDirty);
	return true;
}
#endif
