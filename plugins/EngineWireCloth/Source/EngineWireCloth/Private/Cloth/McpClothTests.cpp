// Copyright (c) 2025 EngineWire Contributors

#include "Cloth/McpCloth.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_CLOTH_ASSET
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Generators/RectangleMeshGenerator.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"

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
#endif
