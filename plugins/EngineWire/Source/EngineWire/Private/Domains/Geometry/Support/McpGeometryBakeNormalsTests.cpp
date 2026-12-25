// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "DynamicMesh/MeshNormals.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBakeNormalsTest, "EngineWire.Geometry.BakeNormals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// The share of an asset's corners, as LOD 0 draws them, whose normal points straight up; -1 without an asset.
double McpShareUp(const UStaticMesh* Mesh)
{
    const FStaticMeshRenderData* Drawn = Mesh ? Mesh->GetRenderData() : nullptr;
    if (!Drawn || Drawn->LODResources.Num() == 0)
    {
        return -1.0;
    }
    const FStaticMeshVertexBuffer& Corners = Drawn->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
    int32 Up = 0;
    for (uint32 Corner = 0; Corner < Corners.GetNumVertices(); ++Corner)
    {
        Up += Corners.VertexTangentZ(Corner).Z > 0.99f ? 1 : 0;
    }
    return static_cast<double>(Up) / FMath::Max(1u, Corners.GetNumVertices());
}
} // namespace

// A bake keeps the normals the actor shows: a leaf card's, all pointing up, stayed no longer than the bake, which computed
// them again. A mesh with a triangle that has none gets them computed, and what moves vertices leaves none of the old shape.
bool FMcpBakeNormalsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(manage_geometry.create_primitive :primitive "sphere" :name "DAILY_A" :radius 100 :location (obj :x 0 :y 0 :z 300000))
(manage_geometry.create_primitive :primitive "box" :name "DAILY_B" :dimensions (obj :x 100 :y 100 :z 100) :location (obj :x 500 :y 0 :z 300000))
)ew"));
    ADynamicMeshActor* Ball = Daily.Actor<ADynamicMeshActor>(TEXT("_A"));
    ADynamicMeshActor* Box = Daily.Actor<ADynamicMeshActor>(TEXT("_B"));
    if (Daily.bOff || !TestNotNull(TEXT("a sphere"), Ball) || !TestNotNull(TEXT("a box"), Box))
    {
        return Daily.bOff;
    }
    const auto MeshOf = [](ADynamicMeshActor* Actor) -> UE::Geometry::FDynamicMesh3& { return Actor->GetDynamicMeshComponent()->GetDynamicMesh()->GetMeshRef(); };
    // How many of a mesh's normals are not what its faces give, by more than about five degrees.
    const auto Stale = [&MeshOf](ADynamicMeshActor* Actor)
    {
        const UE::Geometry::FDynamicMeshNormalOverlay* Normals = MeshOf(Actor).Attributes()->PrimaryNormals();
        UE::Geometry::FMeshNormals Right(&MeshOf(Actor));
        Right.RecomputeOverlayNormals(Normals);
        int32 Count = 0;
        for (const int32 Normal : Normals->ElementIndicesItr())
        {
            Count += Right[Normal].Dot(FVector3d(Normals->GetElement(Normal))) < 0.996 ? 1 : 0;
        }
        return Count;
    };
    Daily.Run(TEXT(R"((manage_geometry.deform_mesh :deform "noise_deform" :actorName "DAILY_A" :strength 30))"));
    TestEqual(TEXT("noise: no normal of the old shape"), Stale(Ball), 0);
    Daily.Run(TEXT(R"((manage_geometry.deform_mesh :deform "smooth" :actorName "DAILY_A" :iterations 8 :strength 0.5))"));
    TestEqual(TEXT("smoothing: none either"), Stale(Ball), 0);

    UE::Geometry::FDynamicMeshNormalOverlay* Normals = MeshOf(Box).Attributes()->PrimaryNormals();
    for (const int32 Normal : Normals->ElementIndicesItr())
    {
        Normals->SetElement(Normal, FVector3f(0.0f, 0.0f, 1.0f));
    }
    const int32 Leaning = Stale(Box);
    Daily.Run(TEXT(R"((manage_geometry.convert_to_static_mesh :actorName "DAILY_B" :outputPath "/Game/DAILY/SM_DAILY"))"));
    TestEqual(TEXT("the bake keeps every normal"), McpShareUp(Daily.Asset<UStaticMesh>(TEXT("SM_"))), 1.0);
    Daily.Run(TEXT(R"((manage_geometry.configure_mesh_lods :lodOp "generate" :actorName "DAILY_B" :lodCount 2 :outputPath "/Game/DAILY/SL_DAILY"))"));
    TestEqual(TEXT("so does the bake with LODs"), McpShareUp(Daily.Asset<UStaticMesh>(TEXT("SL_"))), 1.0);

    Daily.Run(TEXT(R"((manage_geometry.edit_dynamic_mesh :edit "set_vertex_position" :actorName "DAILY_B" :vertexIndex 0 :position (obj :x -90 :y -90 :z -40)))"));
    const int32 Left = Stale(Box);
    AddInfo(FString::Printf(TEXT("normals that lean from their faces: %d, %d once a corner moved"), Leaning, Left));
    TestTrue(TEXT("a corner moved: the normals round it are its faces', the others as they were"), Left > 0 && Left < Leaning);

    Normals = MeshOf(Box).Attributes()->PrimaryNormals();
    Normals->UnsetTriangle(*MeshOf(Box).TriangleIndicesItr().begin());
    TestTrue(TEXT("a triangle without normals is seen"), McpGeometryHandlers::LacksNormals(Box->GetDynamicMeshComponent()->GetDynamicMesh()));
    Daily.Run(TEXT(R"((manage_geometry.convert_to_static_mesh :actorName "DAILY_B" :outputPath "/Game/DAILY/SN_DAILY"))"));
    const double Computed = McpShareUp(Daily.Asset<UStaticMesh>(TEXT("SN_")));
    TestTrue(FString::Printf(TEXT("its asset computes them all (%.2f point up)"), Computed), Computed > 0.0 && Computed < 0.5);
    return true;
}
#endif
