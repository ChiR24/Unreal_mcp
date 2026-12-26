// McpGeometryPreservationTests.cpp — a mesh keeps what a call was not asked to change: a bridge that cannot close leaves it
// alone, an empty triangle list never means the whole mesh, and a mirror does not turn its normals over.

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Geometry/Spatial/McpSpatialDynamic.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveMirroredNormals, "EngineWire.Preservation.MirroredNormals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveMirroredNormals::RunTest(const FString&)
{
    UE::Geometry::FDynamicMesh3 Mesh;
    Mesh.AppendVertex(FVector3d(0,0,0)); Mesh.AppendVertex(FVector3d(1,0,0)); Mesh.AppendVertex(FVector3d(0,1,0));
    Mesh.AppendTriangle(0,1,2);
    FTransform Mirror = FTransform::Identity;
    Mirror.SetScale3D(FVector(-2,3,1));
    const auto A = McpSpatialMeshes::FromDynamicMesh(Mesh, FTransform::Identity);
    const auto B = McpSpatialMeshes::FromDynamicMesh(Mesh, Mirror);
    TestTrue(TEXT("mirroring X does not invert a Z normal"), A.CornerProps.Num() >= 3 && B.CornerProps.Num() >= 3 &&
        FMath::Abs(A.CornerProps[2]) > 0.99 && FMath::IsNearlyEqual(A.CornerProps[2], B.CornerProps[2]));
    return true;
}

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "GeometryScript/MeshSelectionFunctions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveEmptyTriangleList, "EngineWire.Preservation.EmptyTriangleList", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveEmptyTriangleList::RunTest(const FString&)
{
    const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
    bool bSelected = false;
    // The code it is refused with; empty when it is read.
    const auto Refused = [&]() {
        const FString Id = TEXT("preserve-triangle-list");
        FGeometryScriptMeshSelection Selection;
        return McpCaptureResponse(Id, [&] {
            McpGeometryHandlers::ReadTriangleSelection(GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, nullptr, Mesh, Body, Selection, bSelected);
        }, false).ErrorCode;
    };
    TestTrue(TEXT("omission remains legal"), Refused().IsEmpty() && !bSelected);
    Body->SetArrayField(TEXT("triangleIndices"), {});
    TestEqual(TEXT("an empty list is never the entire mesh"), Refused(), FString(TEXT("INVALID_SELECTION")));
    return true;
}

#if MCP_HAS_GEOMETRY_CORE_BOUNDARY_LOOPS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveBridgeLoops, "EngineWire.Preservation.BridgeLoops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveBridgeLoops::RunTest(const FString&)
{
    UDynamicMesh* Target = NewObject<UDynamicMesh>();
    UE::Geometry::FDynamicMesh3 Mesh;
    for (int32 Z : {0, 1}) {
        Mesh.AppendVertex(FVector3d(0,0,Z)); Mesh.AppendVertex(FVector3d(1,0,Z)); Mesh.AppendVertex(FVector3d(0,1,Z));
    }
    Mesh.AppendTriangle(0,1,2);
    Target->SetMesh(MoveTemp(Mesh));
    FString Why;
    int32 Made = 0;
    TestFalse(TEXT("one loop is not filled"), McpGeometryHandlers::BridgeLoops(*Target, Made, Why));
    TestEqual(TEXT("no partial edit"), Target->GetTriangleCount(), 1);
    UE::Geometry::FDynamicMesh3 Pair(Target->GetMeshRef());
    Pair.AppendTriangle(3,5,4);
    Target->SetMesh(MoveTemp(Pair));
    TestTrue(TEXT("matched loops close"), McpGeometryHandlers::BridgeLoops(*Target, Made, Why));
    TestTrue(TEXT("entire strip committed"), Made == 6 && Target->GetMeshRef().IsClosed() && Target->GetTriangleCount() == 8);
    return true;
}
#endif
#endif
#endif
