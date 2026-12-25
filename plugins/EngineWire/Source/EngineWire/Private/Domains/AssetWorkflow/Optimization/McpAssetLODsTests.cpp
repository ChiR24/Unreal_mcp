// Copyright (c) 2025 EngineWire Contributors
//
// generate_lods asks for no consent, so what it takes away must come back: the LODs it replaces with one undo, and an LOD
// with geometry of its own (the artist's work) is replaced only when the call says so, which asks.

#include "Testing/McpIsolatedTest.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "EngineWireSubsystem.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetLodsTest, "EngineWire.AssetWorkflow.GenerateLods",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpAssetLodsTest
{
// A flat square of Side x Side cells, two triangles each.
FMeshDescription Sheet(const int32 Side)
{
    FMeshDescription Made;
    FStaticMeshAttributes Attributes(Made);
    Attributes.Register();
    const FPolygonGroupID Group = Made.CreatePolygonGroup();
    TArray<FVertexInstanceID> Corners;
    for (int32 At = 0; At < (Side + 1) * (Side + 1); ++At)
    {
        const FVertexID Vertex = Made.CreateVertex();
        Attributes.GetVertexPositions()[Vertex] = FVector3f(100.0f * (At % (Side + 1)), 100.0f * (At / (Side + 1)), 0.0f);
        Corners.Add(Made.CreateVertexInstance(Vertex));
        Attributes.GetVertexInstanceNormals()[Corners.Last()] = FVector3f(0.0f, 0.0f, 1.0f);
    }
    for (int32 Cell = 0; Cell < Side * Side; ++Cell)
    {
        const int32 First = Cell + Cell / Side, Above = First + Side + 1;
        Made.CreateTriangle(Group, {Corners[First], Corners[Above], Corners[First + 1]});
        Made.CreateTriangle(Group, {Corners[First + 1], Corners[Above], Corners[Above + 1]});
    }
    return Made;
}

int32 TrianglesOf(const UStaticMesh& Mesh, const int32 LODIndex)
{
    const FMeshDescription* Own = Mesh.IsMeshDescriptionValid(LODIndex) ? Mesh.GetMeshDescription(LODIndex) : nullptr;
    return Own ? Own->Triangles().Num() : 0;
}

// generate_lods of Mesh, three LODs in all.
FMcpCapturedResponse Generate(const UObject& Mesh, const bool bReplace)
{
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("subAction"), TEXT("generate_lods"));
    Payload->SetStringField(TEXT("assetPath"), Mesh.GetPathName());
    Payload->SetNumberField(TEXT("lodCount"), 3);
    if (bReplace)
    {
        Payload->SetBoolField(TEXT("replaceImportedLods"), true);
    }
    const FString Id = TEXT("asset-lods-test");
    return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
}
} // namespace McpAssetLodsTest

bool FMcpAssetLodsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpAssetLodsTest;
    // Under /Temp, which nothing saves: the reply then counts a generated mesh as failed, so the mesh itself is read.
    const FString Folder = TEXT("/Temp/McpLods_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UStaticMesh* Mesh = NewObject<UStaticMesh>(CreatePackage(*(Folder / TEXT("SM_McpLods"))), TEXT("SM_McpLods"), RF_Public | RF_Standalone | RF_Transactional);
    Mesh->GetStaticMaterials().Add(FStaticMaterial());
    Mesh->SetNumSourceModels(1);
    Mesh->CreateMeshDescription(0, Sheet(16));
    Mesh->CommitMeshDescription(0);
    Mesh->Build(true);
    const USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    USkeletalMesh* Skinned = Cube ? DuplicateObject<USkeletalMesh>(Cube, CreatePackage(*(Folder / TEXT("SK_McpLods"))), TEXT("SK_McpLods")) : nullptr;
    ON_SCOPE_EXIT
    {
        GEditor->Trans->Reset(FText::FromString(TEXT("Mcp LOD test")));
        for (UObject* Made : TArray<UObject*>{Mesh, Skinned})
        {
            if (Made)
            {
                Made->ClearFlags(RF_Public | RF_Standalone);
                Made->GetPackage()->SetDirtyFlag(false);
                Made->MarkAsGarbage();
            }
        }
    };

    Generate(*Mesh, false);
    TestEqual(TEXT("three LODs"), Mesh->GetNumSourceModels(), 3);
    TestTrue(TEXT("each reduced from LOD 0"), TrianglesOf(*Mesh, 1) == 0 && TrianglesOf(*Mesh, 2) == 0);
    TestTrue(TEXT("and drawn with fewer triangles"), Mesh->GetNumTriangles(1) < Mesh->GetNumTriangles(0) && Mesh->GetNumTriangles(2) < Mesh->GetNumTriangles(1));
    TestTrue(TEXT("one undo"), GEditor->UndoTransaction());
    TestEqual(TEXT("takes them back"), Mesh->GetNumSourceModels(), 1);

    // The artist's own second LOD.
    Mesh->SetNumSourceModels(2);
    Mesh->CreateMeshDescription(1, Sheet(3));
    Mesh->CommitMeshDescription(1);
    Mesh->Build(true);
    const FMcpCapturedResponse Refused = Generate(*Mesh, false);
    TestTrue(FString::Printf(TEXT("a mesh with an LOD of its own is left out, and why (%s)"), *Refused.Message),
             !Refused.bSuccess && Refused.Message.Contains(TEXT("geometry of its own")) && Refused.Message.Contains(TEXT("replaceImportedLods")));
    TestTrue(TEXT("and unchanged"), Mesh->GetNumSourceModels() == 2 && TrianglesOf(*Mesh, 1) == 18);

    Generate(*Mesh, true);
    TestTrue(TEXT("asked to, it is replaced"), Mesh->GetNumSourceModels() == 3 && TrianglesOf(*Mesh, 1) == 0);
    TestTrue(TEXT("by one reduced from LOD 0"), Mesh->GetNumTriangles(1) > 18);
    TestTrue(TEXT("one undo again"), GEditor->UndoTransaction());
    TestTrue(FString::Printf(TEXT("brings the artist's LOD back whole (%d LODs, %d triangles)"), Mesh->GetNumSourceModels(), TrianglesOf(*Mesh, 1)),
             Mesh->GetNumSourceModels() == 2 && TrianglesOf(*Mesh, 1) == 18);

    // A skeletal mesh: the same, by the engine's own reduction.
    if (TestNotNull(TEXT("a skeletal mesh"), Skinned))
    {
        const int32 Before = Skinned->GetLODNum();
        const FMcpCapturedResponse Reduced = Generate(*Skinned, false);
        TestEqual(FString::Printf(TEXT("three LODs of a skeletal mesh (%s)"), *Reduced.Message), Skinned->GetLODNum(), 3);
        TestTrue(TEXT("one undo there too"), GEditor->UndoTransaction());
        TestEqual(TEXT("takes them back"), Skinned->GetLODNum(), Before);
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
