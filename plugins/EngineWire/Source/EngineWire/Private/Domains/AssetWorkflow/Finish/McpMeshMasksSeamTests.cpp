// McpMeshMasksSeamTests.cpp: a floor that meets a wall along a seam of very unevenly sized triangles is shut in alike all along it.
#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DynamicMesh/DynamicMesh3.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshMasksSeamTest, "EngineWire.AssetWorkflow.MeshMasksSeam", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMeshMasksSeamTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    constexpr int32 Num = 41;
    UE::Geometry::FDynamicMesh3 Mesh;
    const auto Row = [&Mesh](double Y, double Low, double High)
    {
        TArray<int32> Ids;
        double X = 0.0;
        for (int32 I = 0; I < Num; ++I)
        {
            Ids.Add(Mesh.AppendVertex(FVector3d(X, Y, I % 2 == 0 ? Low : High)));
            X += I % 3 == 0 ? 1.0 : 7.0;
        }
        return Ids;
    };
    const TArray<int32> Rows[] = {Row(-100.0, 0.0, 0.0), Row(0.0, 0.0, 0.0), Row(0.0, 2.0, 60.0), Row(0.0, 100.0, 100.0)};
    for (int32 R = 0; R < 3; ++R)
    {
        for (int32 I = 0; I + 1 < Num; ++I)
        {
            Mesh.AppendTriangle(Rows[R][I], Rows[R + 1][I + 1], Rows[R][I + 1]);
            Mesh.AppendTriangle(Rows[R][I], Rows[R + 1][I], Rows[R + 1][I + 1]);
        }
    }
    TestTrue(TEXT("the floor looks up and the wall over the floor"), Mesh.GetTriNormal(0).Z > 0.9 && Mesh.GetTriNormal(2 * Num).Y < -0.9);
    McpMeshMasks::FSettings Settings;
    Settings.Rays = 64;
    Settings.Distance = 20.0;
    Settings.Blur = 0;
    const McpMeshMasks::FBaked Baked = McpMeshMasks::Bake(Mesh, Settings);
    float Least = 1.0f, Most = 0.0f;
    for (int32 I = 10; I < Num - 10; ++I)
    {
        Least = FMath::Min(Least, Baked.Colors[Rows[1][I]].X);
        Most = FMath::Max(Most, Baked.Colors[Rows[1][I]].X);
    }
    TestTrue(FString::Printf(TEXT("the seam is %.3f to %.3f open"), Least, Most), Most - Least < 0.02f && Least > 0.2f && Most < 0.95f);
    return true;
}
#endif
