// McpGeometrySdfTests.cpp — a shape that is nowhere on the mesh is told of at once, and one that is keeps its material id when
// the mesh is simplified.

#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshActor.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGeometrySdfTest, "EngineWire.Geometry.SdfHiddenShape",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpGeometrySdfTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("the plugin"), Subsystem))
    {
        return false;
    }
    const FString Name = TEXT("McpSdfTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const auto Ask = [&](const FString& Json)
    {
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json.Replace(TEXT("NAME"), *Name, ESearchCase::CaseSensitive)), Payload);
        return McpCaptureResponse(Name, [&] { Subsystem->RunHandlerInProcess(Name, TEXT("manage_geometry"), Payload, nullptr); }, false);
    };
    // A body, an eye sunk into it, an eye that stands out of it, and a cut beside it.
    const FMcpCapturedResponse Made = Ask(TEXT(R"({"subAction":"create_sdf","name":"NAME","location":{"x":0,"y":0,"z":600000},"resolution":128,"shapes":[
        {"type":"sphere","radius":300}, {"type":"sphere","center":{"x":270,"y":0,"z":0},"radius":14,"materialId":1},
        {"type":"sphere","center":{"x":0,"y":298,"z":0},"radius":14,"materialId":2}, {"type":"sphere","center":{"x":0,"y":0,"z":500},"radius":20,"operation":"subtract"}]})"));
    const TArray<TSharedPtr<FJsonValue>>* Told = nullptr;
    if (!TestTrue(FString::Printf(TEXT("the mesh is made (%s)"), *Made.Message), Made.bSuccess && Made.Result.IsValid()))
    {
        return false;
    }
    ADynamicMeshActor* Actor = Cast<ADynamicMeshActor>(McpHandlerUtils::FindActorByName(Name));
    if (Made.Result->TryGetArrayField(TEXT("warnings"), Told))
    {
        for (const TSharedPtr<FJsonValue>& Each : *Told)
        {
            AddInfo(Each->AsString());
        }
    }
    TestTrue(TEXT("two of its shapes are nowhere on it"), Made.Result->TryGetArrayField(TEXT("warnings"), Told) && Told->Num() == 2 &&
             (*Told)[0]->AsString().Contains(TEXT("shapes [1] are nowhere on the mesh")) && (*Told)[1]->AsString().Contains(TEXT("shapes [3] cut nothing")));
    const auto TrianglesOf = [Actor](int32 Material)
    {
        int32 Count = 0;
        Actor->GetDynamicMeshComponent()->GetDynamicMesh()->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Mesh)
        {
            for (const int32 Tid : Mesh.TriangleIndicesItr())
            {
                Count += Mesh.Attributes()->GetMaterialID()->GetValue(Tid) == Material;
            }
        });
        return Count;
    };
    if (TestNotNull(TEXT("its actor"), Actor))
    {
        const int32 Body = TrianglesOf(0), Eye = TrianglesOf(2);
        TestTrue(TEXT("the eye that stands out has triangles, the sunk one none"), Eye > 0 && TrianglesOf(1) == 0);
        const FMcpCapturedResponse Less = Ask(FString::Printf(TEXT(R"({"subAction":"simplify_mesh","actorName":"NAME","targetTriangleCount":%d})"), (Body + Eye) / 5));
        AddInfo(FString::Printf(TEXT("body %d and eye %d triangles; simplified to a fifth: %d and %d"), Body, Eye, TrianglesOf(0), TrianglesOf(2)));
        TestTrue(TEXT("it keeps its material when the mesh is simplified to a fifth"), Less.bSuccess && TrianglesOf(2) > 0);
        Actor->GetWorld()->EditorDestroyActor(Actor, false);
    }
    return true;
}
#endif
