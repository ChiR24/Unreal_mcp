// Copyright (c) 2025 EngineWire Contributors

#include "Flesh/McpFlesh.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FLESH
#include "ChaosFlesh/FleshCollection.h"
#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Generators/MinimalBoxMeshGenerator.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "Misc/AutomationTest.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFleshTest, "EngineWire.Physics.Flesh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A unit cube of 100 cm cut into five tets (four corners and the middle one), all turned the same way.
TUniquePtr<FFleshCollection> FleshCube(const TFunction<void(TArray<FVector>&, TArray<FIntVector4>&)>& Break = nullptr)
{
	TArray<FVector> Vertices;
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Vertices.Add(FVector(Corner & 1, (Corner >> 1) & 1, (Corner >> 2) & 1) * 100.0);
	}
	TArray<FIntVector4> Tets = {{0, 1, 2, 4}, {3, 2, 1, 7}, {5, 4, 7, 1}, {6, 7, 4, 2}, {1, 2, 4, 7}};
	if (Break)
	{
		Break(Vertices, Tets);
	}
	return TUniquePtr<FFleshCollection>(FFleshCollection::NewFleshCollection(Vertices, Tets, false));
}

FString FleshChecks(const TSharedPtr<FJsonObject>& Verdict, const TCHAR* Field)
{
	FString Out;
	for (const TSharedPtr<FJsonValue>& Row : Verdict->GetArrayField(Field))
	{
		Out += Row->AsObject()->GetStringField(TEXT("check")) + TEXT(" ");
	}
	return Out.TrimEnd();
}
} // namespace

bool FMcpFleshTest::RunTest(const FString& Parameters)
{
	using McpFlesh::Verify;
	const TSharedPtr<FJsonObject> Sound = Verify(TEXT("Test"), *FleshCube(), 25.0);
	TestEqual(TEXT("a cube of five tets is sound"), Sound->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("five tets"), static_cast<int32>(Sound->GetNumberField(TEXT("tetrahedra"))), 5);
	TestEqual(TEXT("they fill the cube"), Sound->GetNumberField(TEXT("volumeCm3")), 1.0e6, 1.0);
	TestEqual(TEXT("nothing holds it"), FleshChecks(Sound, TEXT("notes")), FString(TEXT("unconstrained")));

	const TSharedPtr<FJsonObject> Flipped = Verify(TEXT("Test"), *FleshCube([](TArray<FVector>&, TArray<FIntVector4>& Tets) { Swap(Tets[2].X, Tets[2].Y); }), 25.0);
	TestEqual(TEXT("one tet turned the other way is inverted"), FleshChecks(Flipped, TEXT("problems")), FString(TEXT("inverted")));
	const TSharedPtr<FJsonObject> Flat = Verify(TEXT("Test"), *FleshCube([](TArray<FVector>& Vertices, TArray<FIntVector4>& Tets) {
		Vertices.Add(FVector(50.0, 50.0, 0.0));
		Tets.Add(FIntVector4(0, 1, 2, 8));  // four points on the floor
	}), 25.0);
	TestTrue(TEXT("a flat tet is degenerate"), FleshChecks(Flat, TEXT("problems")).Contains(TEXT("degenerate")));
	const TSharedPtr<FJsonObject> Thin = Verify(TEXT("Test"), *FleshCube([](TArray<FVector>& Vertices, TArray<FIntVector4>& Tets) {
		Vertices.Add(FVector(400.0, 0.0, 0.0));
		Vertices.Add(FVector(400.0, 100.0, 0.0));
		Vertices.Add(FVector(400.0, 0.0, 10.0));
		Tets.Add(FIntVector4(1, 8, 9, 10));  // 300 cm long, 10 cm tall: an aspect ratio of about 32
	}), 25.0);
	TestEqual(TEXT("a long thin tet is a sliver"), FleshChecks(Thin, TEXT("problems")), FString(TEXT("sliver")));
	const TSharedPtr<FJsonObject> Bad = Verify(TEXT("Test"), *FleshCube([](TArray<FVector>& Vertices, TArray<FIntVector4>& Tets) {
		Vertices[3].X = std::numeric_limits<double>::quiet_NaN();
		Tets.Add(FIntVector4(0, 0, 1, 2));
	}), 25.0);
	TestTrue(TEXT("a repeated corner is a bad index"), FleshChecks(Bad, TEXT("problems")).Contains(TEXT("bad_index")));
	TestTrue(TEXT("a NaN corner is non-finite"), FleshChecks(Bad, TEXT("problems")).Contains(TEXT("non_finite")));

	TUniquePtr<FFleshCollection> Pinned = FleshCube();
	GeometryCollection::Facades::FVertexBoneWeightsFacade Weights(*Pinned);
	Weights.DefineSchema();
	Weights.SetVertexArrayKinematic({0, 1, 2, 3});
	const TSharedPtr<FJsonObject> Held = Verify(TEXT("Test"), *Pinned, 25.0);
	TestEqual(TEXT("four kinematic floor corners"), static_cast<int32>(Held->GetNumberField(TEXT("kinematicVertices"))), 4);
	TestEqual(TEXT("and then nothing to note"), FleshChecks(Held, TEXT("notes")), FString());

	UE::Geometry::FMinimalBoxMeshGenerator Box;
	Box.Box = UE::Geometry::FOrientedBox3d(FVector3d::Zero(), FVector3d(50.0, 50.0, 100.0));
	UE::Geometry::FDynamicMesh3 Surface(&Box.Generate());
	const TUniquePtr<FFleshCollection> Stuffed = McpFlesh::Tetrahedralize(Surface, 20.0);
	TestTrue(TEXT("a closed box has an inside"), Stuffed.IsValid());
	if (Stuffed)
	{
		const TSharedPtr<FJsonObject> Made = Verify(TEXT("Test"), *Stuffed, 25.0);
		TestEqual(TEXT("isosurface stuffing makes a sound mesh"), Made->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
		TestEqual(TEXT("that fills the box"), Made->GetNumberField(TEXT("volumeCm3")), 100.0 * 100.0 * 200.0, 100.0 * 100.0 * 200.0 * 0.02);
	}
	return true;
}
#endif
