// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Buildings/McpBuilding.h"
#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBuildingSolidTest, "EngineWire.Environment.Building.Solid",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers for the kit shell, nothing written: unit cubes meeting face to face are one shell of their summed
// volume; a ring round an empty cell has genus 1, with its pieces and itself turned too; cells smaller than the cube
// share exactly the overlap, and the shell does not hold; cells larger leave one shell per piece.
bool FMcpBuildingSolidTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBuilding;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("the engine cube"), Cube)) return false;
    const auto Kit = [&](double Cell, const FIntVector& Size, const TArray<int32>& Placed, double Yaw = 0.0)
    {
        McpModuleAssembly::FModuleRequest Request;
        Request.Cell = FVector(Cell, 100.0, 100.0);
        Request.Pieces.Add({Cube, 1.0});
        Request.In.Size = Size;
        Request.In.Variants.SetNum(3);
        Request.In.Variants[0].Module = 0;
        Request.In.Variants[2].Module = 0;
        Request.In.Variants[2].Turns = 1;
        return MergeKit(Request, Placed, FTransform(FRotator(0.0, Yaw, 0.0), FVector(5000.0, -3000.0, 200.0)), FString(), false);
    };
    const FKitSolid Row = Kit(100.0, FIntVector(3, 1, 1), {0, 0, 0});
    TestTrue(FString::Printf(TEXT("a row of cubes holds (%s)"), *Row.Why), Row.bOk && Row.bHolds && Row.bManifold);
    TestEqual(TEXT("one shell"), Row.Shells, 1);
    TestEqual(TEXT("its volume the three cubes'"), Row.Volume, 3e6, 3.0);
    TestTrue(FString::Printf(TEXT("no shared volume (%g cm3)"), Row.Overlap), Row.Overlap <= 3.0);

    const FKitSolid Court = Kit(100.0, FIntVector(3, 3, 1), {0, 0, 0, 0, 1, 0, 0, 0, 0});
    TestTrue(FString::Printf(TEXT("a court holds (%s)"), *Court.Why), Court.bHolds);
    TestEqual(TEXT("a court has genus 1"), Court.Genus, 1);
    TestEqual(TEXT("eight cubes' volume"), Court.Volume, 8e6, 8.0);

    // Every other piece a quarter turn, the building turned 37 degrees: the faces still meet exactly and fuse.
    const FKitSolid Turned = Kit(100.0, FIntVector(3, 3, 1), {0, 2, 0, 2, 1, 2, 0, 2, 0}, 37.0);
    TestTrue(FString::Printf(TEXT("a turned court holds (%s)"), *Turned.Why), Turned.bHolds);
    TestEqual(TEXT("a turned court has genus 1"), Turned.Genus, 1);
    TestEqual(TEXT("one shell, turned"), Turned.Shells, 1);

    const FKitSolid Tight = Kit(90.0, FIntVector(3, 1, 1), {0, 0, 0});
    TestTrue(TEXT("cells under the cube: measured, not holding"), Tight.bOk && Tight.bManifold && !Tight.bHolds);
    TestEqual(TEXT("the two 10 cm overlaps"), Tight.Overlap, 2.0 * 10.0 * 100.0 * 100.0, 3.0);

    const FKitSolid Loose = Kit(110.0, FIntVector(3, 1, 1), {0, 0, 0});
    TestTrue(TEXT("cells over the cube: closed, apart"), Loose.bHolds && Loose.Shells == 3);
    return true;
}
#endif
