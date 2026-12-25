// Copyright (c) 2025 EngineWire Contributors

#include "Testing/McpIsolatedTest.h"
#include "Mesh/McpMeshHarden.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMeshToMeshDescription.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/StaticMesh.h"
#include "EngineWireSubsystem.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshHardenTest, "EngineWire.World.MeshHarden",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshHardenUndoTest, "EngineWire.World.MeshHardenUndo",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 100 cm cube, each face with its own four corners (an unwelded import), wound as Unreal draws a front face
// ((c - a) x (b - a) out). Flip lists faces wound the other way; bOpenTop leaves the top out; Sliver adds a face with
// no area on the bottom.
UE::Geometry::FDynamicMesh3 Cube(std::initializer_list<int32> Flip, bool bOpenTop = false, bool bSliver = false)
{
	using UE::Geometry::FIndex3i;
	static const int32 Faces[6][4] = {{4, 6, 7, 5}, {0, 1, 3, 2}, {1, 5, 7, 3}, {0, 2, 6, 4}, {2, 3, 7, 6}, {0, 4, 5, 1}};
	UE::Geometry::FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	for (int32 Face = bOpenTop ? 1 : 0; Face < 6; ++Face)
	{
		int32 Quad[4];
		for (int32 K = 0; K < 4; ++K)
		{
			const int32 Corner = Faces[Face][K];
			Quad[K] = Mesh.AppendVertex(FVector3d((Corner & 1) ? 100.0 : 0.0, (Corner & 2) ? 100.0 : 0.0, (Corner & 4) ? 100.0 : 0.0));
		}
		const bool bFlip = TArray<int32>(Flip).Contains(Face);
		Mesh.AppendTriangle(bFlip ? FIndex3i(Quad[0], Quad[2], Quad[1]) : FIndex3i(Quad[0], Quad[1], Quad[2]));
		Mesh.AppendTriangle(bFlip ? FIndex3i(Quad[0], Quad[3], Quad[2]) : FIndex3i(Quad[0], Quad[2], Quad[3]));
	}
	// Facet normals that agree with the winding as authored (an inside-out export carries inward normals with its faces).
	UE::Geometry::FMeshNormals::InitializeOverlayToPerTriangleNormals(Mesh.Attributes()->PrimaryNormals());
	if (bSliver)
	{
		Mesh.AppendTriangle(FIndex3i(Mesh.AppendVertex(FVector3d(10, 10, 0)), Mesh.AppendVertex(FVector3d(20, 20, 0)), Mesh.AppendVertex(FVector3d(30, 30, 0))));
	}
	return Mesh;
}

// The cube's signed volume as check_mesh measures it: positive when wound outward.
double Volume(const UE::Geometry::FDynamicMesh3& Mesh)
{
	double Out = 0.0;
	for (const int32 Triangle : Mesh.TriangleIndicesItr())
	{
		const UE::Geometry::FIndex3i C = Mesh.GetTriangle(Triangle);
		Out += Mesh.GetVertex(C.A).Dot(Mesh.GetVertex(C.C).Cross(Mesh.GetVertex(C.B))) / 6.0;
	}
	return Out;
}

// Faces whose normals point against their winding: none, when turned faces took their normals with them.
int32 NormalsAgainstWinding(const UE::Geometry::FDynamicMesh3& Mesh)
{
	int32 Out = 0;
	const UE::Geometry::FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
	for (const int32 Triangle : Mesh.TriangleIndicesItr())
	{
		FVector3f A, B, C;
		Normals->GetTriElements(Triangle, A, B, C);
		Out += FVector3d(A + B + C).Dot(Mesh.GetTriNormal(Triangle)) <= 0.0 ? 1 : 0;
	}
	return Out;
}

int32 OpenEdges(const UE::Geometry::FDynamicMesh3& Mesh)
{
	int32 Out = 0;
	for (const int32 Edge : Mesh.EdgeIndicesItr())
	{
		Out += Mesh.IsBoundaryEdge(Edge) ? 1 : 0;
	}
	return Out;
}
} // namespace

bool FMcpMeshHardenTest::RunTest(const FString& Parameters)
{
	using UE::Geometry::FDynamicMesh3;
	using namespace McpMeshHarden;
	{
		FDynamicMesh3 Mesh = Cube({});
		const McpMeshHarden::FStats Stats = Harden(Mesh, FOptions());
		TestEqual(TEXT("sound unwelded cube: nothing turned"), Stats.TrianglesTurned + Stats.PiecesTurned, 0);
		TestEqual(TEXT("sound unwelded cube: its 12 seams welded"), Stats.SeamEdgesWelded, 12);
		TestEqual(TEXT("sound unwelded cube: closed"), OpenEdges(Mesh), 0);
		TestEqual(TEXT("sound unwelded cube: volume kept"), Volume(Mesh), 1.0e6, 1.0);
	}
	{
		FDynamicMesh3 Mesh = Cube({2});
		const McpMeshHarden::FStats Stats = Harden(Mesh, FOptions());
		TestEqual(TEXT("one face wound against the rest: its 2 triangles turned"), Stats.TrianglesTurned, 2);
		TestEqual(TEXT("one face wound against the rest: then closed"), OpenEdges(Mesh), 0);
		TestEqual(TEXT("one face wound against the rest: outward"), Volume(Mesh), 1.0e6, 1.0);
		TestEqual(TEXT("one face wound against the rest: normals turned with it"), NormalsAgainstWinding(Mesh), 0);
	}
	{
		FDynamicMesh3 Mesh = Cube({0, 1, 2, 3, 4, 5});
		const McpMeshHarden::FStats Stats = Harden(Mesh, FOptions());
		TestEqual(TEXT("inside-out cube: no face disagrees with its neighbours"), Stats.TrianglesTurned, 0);
		TestEqual(TEXT("inside-out cube: the closed piece is turned outward"), Stats.PiecesTurned, 1);
		TestEqual(TEXT("inside-out cube: outward"), Volume(Mesh), 1.0e6, 1.0);
		TestEqual(TEXT("inside-out cube: normals turned with it"), NormalsAgainstWinding(Mesh), 0);
	}
	{
		FDynamicMesh3 Mesh = Cube({0, 1, 2, 3, 4, 5}, true);
		const double Was = Volume(Mesh);
		const McpMeshHarden::FStats Stats = Harden(Mesh, FOptions());
		TestEqual(TEXT("open box wound inward (a room seen from inside): kept as authored"), Stats.PiecesTurned + Stats.TrianglesTurned, 0);
		TestEqual(TEXT("open box: the same winding"), Volume(Mesh), Was, 1.0);
		TestEqual(TEXT("open box: only the top's 4 edges stay open"), OpenEdges(Mesh), 4);
	}
	{
		FDynamicMesh3 Mesh = Cube({}, false, true);
		const McpMeshHarden::FStats Stats = Harden(Mesh, FOptions());
		TestEqual(TEXT("sliver: removed"), Stats.DegenerateRemoved, 1);
		TestEqual(TEXT("sliver: the cube's 12 triangles left"), Mesh.TriangleCount(), 12);
	}
	{
		FDynamicMesh3 Mesh = Cube({2});
		FOptions Off;
		Off.bOrient = false;
		const McpMeshHarden::FStats Stats = Harden(Mesh, Off);
		TestEqual(TEXT("orient off: nothing turned"), Stats.TrianglesTurned, 0);
		TestTrue(TEXT("orient off: the flipped face's seams stay open"), OpenEdges(Mesh) > 0);
	}
	return true;
}

// The action on a mesh asset: the unwelded cube's 24 corners become 8, and one undo gives the 24 back.
bool FMcpMeshHardenUndoTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	const FString Path = TEXT("/Temp/McpHarden_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/SM_McpHarden");
	UStaticMesh* Mesh = NewObject<UStaticMesh>(CreatePackage(*Path), TEXT("SM_McpHarden"), RF_Public | RF_Standalone | RF_Transactional);
	ON_SCOPE_EXIT
	{
		GEditor->Trans->Reset(FText::FromString(TEXT("Mcp harden test")));
		Mesh->ClearFlags(RF_Public | RF_Standalone);
		Mesh->GetPackage()->SetDirtyFlag(false);
		Mesh->MarkAsGarbage();
	};
	const UE::Geometry::FDynamicMesh3 Unwelded = Cube({});
	FMeshDescription Source;
	FStaticMeshAttributes(Source).Register();
	FDynamicMeshToMeshDescription Converter;
	Converter.Convert(&Unwelded, Source);
	Mesh->GetStaticMaterials().Add(FStaticMaterial());
	Mesh->SetNumSourceModels(1);
	Mesh->CreateMeshDescription(0, MoveTemp(Source));
	Mesh->CommitMeshDescription(0);
	Mesh->Build(true);
	const auto Corners = [Mesh]
	{
		const FMeshDescription* Now = Mesh->GetMeshDescription(0);
		return Now ? Now->Vertices().Num() : 0;
	};
	TestEqual(TEXT("each face has corners of its own"), Corners(), 24);
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("meshPath"), Mesh->GetPathName());
	Payload->SetBoolField(TEXT("save"), false);
	const FString Id = TEXT("mesh-harden-undo-test");
	const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { McpMeshHarden::HandleHardenMesh(*GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, Payload, nullptr); }, false);
	TestTrue(FString::Printf(TEXT("hardened (%s)"), *Reply.Message), Reply.bSuccess && Corners() == 8);
	TestTrue(TEXT("one undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("gives the geometry back"), Corners(), 24);
	return true;
}
#endif
