// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/Material.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInvertedUvTest, "EngineWire.ControlActor.InvertedUvs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A cube whose vertices store the wrong binormal sign: told where a normal map is lit by it, not of a material without one, nor
// of a Nanite mesh, which never reads that sign.
bool FMcpInvertedUvTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_custom_expression" :id "up" :outputType "Float3" :code "return float3(0, 0, 1);")
  (obj :edit "connect_nodes" :from "$up" :to "Main.Normal")))
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath "/Game/DAILY/SM_DAILY")
)ew"));
    UStaticMesh* Mesh = Daily.Asset<UStaticMesh>(TEXT("SM_"));
    UMaterial* Material = Daily.Asset<UMaterial>(TEXT("M_"));
    FStaticMeshRenderData* Drawn = Mesh ? Mesh->GetRenderData() : nullptr;
    if (Daily.bOff || !TestTrue(TEXT("a cube and a material"), Material && Drawn && Drawn->LODResources.Num() > 0))
    {
        return Daily.bOff;
    }
    // Before anything looks at the mesh: what is found is kept for as long as its build is the same.
    FStaticMeshVertexBuffer& Corners = Drawn->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
    for (uint32 Corner = 0; Corner < Corners.GetNumVertices(); ++Corner)
    {
        const FVector4f X = Corners.VertexTangentX(Corner), Z = Corners.VertexTangentZ(Corner);
        Corners.SetVertexTangents(Corner, FVector3f(X), -FVector3f(Corners.VertexTangentY(Corner)), FVector3f(Z));
    }
    Daily.Run(TEXT(R"((control_actor.spawn :spawnKind "class" :meshPath "/Game/DAILY/SM_DAILY" :actorName "DAILY_A" :location (list 0 0 300000)))"));
    const AStaticMeshActor* Actor = Daily.Actor<AStaticMeshActor>(TEXT("_A"));
    UMaterialInterface* Plain = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    if (!TestTrue(TEXT("its actor and a material without a normal map"), Actor && Plain))
    {
        return false;
    }
    const auto Told = [&]()
    {
        TArray<McpContentAudit::FIssue> Issues;
        FString Error;
        TestTrue(TEXT("the check runs"), McpContentAudit::FindUnfinished(Actor, Issues, Error));
        return Issues.ContainsByPredicate([](const McpContentAudit::FIssue& Each) { return Each.Kind == TEXT("uv_inversion"); });
    };
    UStaticMeshComponent* Part = Actor->GetStaticMeshComponent();
    Part->SetMaterial(0, Plain);
    TestFalse(TEXT("nothing is said while no normal map is lit by it"), Told());
    Part->SetMaterial(0, Material);
    TestTrue(TEXT("a normal map lit inside out is told of"), Told());
    MCP_STATIC_MESH_NANITE_SETTINGS(Mesh).bEnabled = true;
    TestFalse(TEXT("but not on a Nanite mesh"), Told());
    MCP_STATIC_MESH_NANITE_SETTINGS(Mesh).bEnabled = false;
    return true;
}
#endif
