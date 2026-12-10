#include "Domains/AI/Reach/McpReach.h"
#include "Domains/AI/Reach/McpReachGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DynamicMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicMeshActor.h"
#include "DynamicMeshEditor.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Generators/MinimalBoxMeshGenerator.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReachMathTest, "EngineWire.AI.ReachMath",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The jump a default Character makes (420 cm/s up, 980 cm/s^2, 600 cm/s): 90 cm high; on level ground it clears
// 600 * 2 * 420 / 980 cm; higher than its apex it reaches nothing; a drop carries it farther; its arc ends on the target.
bool FMcpReachMathTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpReach::FMover Mover;
    Mover.JumpZ = 420.0;
    Mover.Gravity = 980.0;
    Mover.Speed = 600.0;
    TestEqual(TEXT("apex"), McpReach::Apex(Mover), 90.0, 0.01);
    TestEqual(TEXT("reach on level ground"), McpReach::Reach(Mover, 0.0), 600.0 * 840.0 / 980.0, 0.01);
    TestTrue(TEXT("nothing above the apex"), McpReach::Reach(Mover, 90.5) < 0.0);
    TestTrue(TEXT("just under the apex still lands"), McpReach::Reach(Mover, 89.0) > 0.0);
    TestTrue(TEXT("a drop carries farther than level ground"), McpReach::Reach(Mover, -300.0) > McpReach::Reach(Mover, 0.0));
    const FVector From(0.0, 0.0, 0.0);
    const FVector To(300.0, 0.0, 50.0);
    const TArray<FVector> Points = McpReach::Arc(Mover, From, To, 8);
    TestEqual(TEXT("eight points"), Points.Num(), 8);
    TestTrue(TEXT("the last is the landing"), Points.Last().Equals(To, 0.01));
    double Highest = 0.0;
    for (const FVector& Point : Points) Highest = FMath::Max(Highest, Point.Z);
    TestTrue(TEXT("it rises above the landing on the way"), Highest > To.Z && Highest <= 90.0 + 0.01);

    // The rim: only a reached group standing on the outermost cells counts, and a wider try grows X and Y only.
    McpReach::FGraph Graph;
    Graph.GroupCount = 2;
    Graph.Rim = {false, true};
    TestFalse(TEXT("a reached room inside the area is no rim"), McpReach::ReachesRim(Graph, {true, false}));
    TestTrue(TEXT("a reached room on the rim is"), McpReach::ReachesRim(Graph, {true, true}));
    const FBox Wider = McpReach::Widen(FBox(FVector(0.0), FVector(100.0)), 50.0);
    TestTrue(TEXT("widened in X and Y, not Z"), Wider.Min.Equals(FVector(-50.0, -50.0, 0.0)) && Wider.Max.Equals(FVector(150.0, 150.0, 100.0)));
    return true;
}

namespace
{
// The editor's own level, far from anything in it.
const FVector ReachTestOrigin(-4.1e6, 4.1e6, 0.0);

// A box of the engine cube, Size cm, its middle at Center.
AActor* ReachTestBox(UWorld* World, UStaticMesh* Cube, const FVector& Center, const FVector& Size)
{
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(ReachTestOrigin + Center, FRotator::ZeroRotator);
    Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
    Actor->SetActorScale3D(Size / 100.0);
    return Actor;
}

// One mesh of boxes whose collision is its own one-sided triangles, as manage_geometry and a building's solid shell
// make it.
AActor* ReachTestShell(UWorld* World, const TArray<FBox>& Boxes)
{
    UE::Geometry::FDynamicMesh3 Mesh;
    for (const FBox& Box : Boxes)
    {
        UE::Geometry::FMinimalBoxMeshGenerator Generator;
        Generator.Box = UE::Geometry::FOrientedBox3d(UE::Geometry::FAxisAlignedBox3d(Box.Min, Box.Max));
        const UE::Geometry::FDynamicMesh3 Part(&Generator.Generate());
        UE::Geometry::FMeshIndexMappings Maps;
        UE::Geometry::FDynamicMeshEditor(&Mesh).AppendMesh(&Part, Maps);
    }
    ADynamicMeshActor* Actor = World->SpawnActor<ADynamicMeshActor>(ReachTestOrigin, FRotator::ZeroRotator);
    UDynamicMeshComponent* Component = Actor->GetDynamicMeshComponent();
    if (!Component->IsRegistered())
    {
        Component->RegisterComponent();
    }
    Component->SetMesh(MoveTemp(Mesh));
    Component->EnableComplexAsSimpleCollision();
    return Actor;
}

// The graph over Min-Max (from the origin), as prove_reachable samples it.
McpReach::FGraph ReachTestGraph(UWorld* World, const FVector& Min, const FVector& Max)
{
    return McpReach::Build(World, McpReach::FMover(), FBox(ReachTestOrigin + Min, ReachTestOrigin + Max), 400, FPlatformTime::Seconds() + 10.0, {});
}

// How many of the graph's feet stand in Min-Max (from the origin).
int32 ReachTestFeet(const McpReach::FGraph& Graph, const FVector& Min, const FVector& Max)
{
    const FBox Box(ReachTestOrigin + Min, ReachTestOrigin + Max);
    int32 Count = 0;
    for (const FVector& Feet : Graph.Feet)
    {
        Count += Box.IsInsideOrOn(Feet) ? 1 : 0;
    }
    return Count;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReachColumnsTest, "EngineWire.AI.ReachColumns",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Each column finds the floors in the area, whatever stands over it: the floor of a hollow building made as one mesh
// under its roof over the area; a floor under more blockers than a column passes.
bool FMcpReachColumnsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("engine cube"), Cube) || !TestNotNull(TEXT("a test world"), World))
    {
        return false;
    }
    TArray<AActor*> Made;
    // A shop as one mesh: a floor (top at 20) and a roof 3 m over it (320 to 340).
    Made.Add(ReachTestShell(World, {FBox(FVector(-300, -300, 0), FVector(300, 300, 20)), FBox(FVector(-300, -300, 320), FVector(300, 300, 340))}));
    const FVector ShopFloor(-300, -300, 19), ShopFloorTop(300, 300, 21);
    TestTrue(TEXT("the shop's floor, its roof over the area"), ReachTestFeet(ReachTestGraph(World, FVector(-250, -250, -50), FVector(250, 250, 250)), ShopFloor, ShopFloorTop) > 0);

    // A floor under thirteen slabs stacked over the area, more than a column passes.
    Made.Add(ReachTestBox(World, Cube, FVector(0, 4000, 10), FVector(400, 400, 20)));
    for (int32 Slab = 0; Slab < 13; ++Slab)
    {
        Made.Add(ReachTestBox(World, Cube, FVector(0, 4000, 1000 + 60 * Slab), FVector(400, 400, 10)));
    }
    TestTrue(TEXT("the floor under thirteen slabs"),
             ReachTestFeet(ReachTestGraph(World, FVector(-150, 3850, -50), FVector(150, 4150, 300)), FVector(-200, 3800, 19), FVector(200, 4200, 21)) > 0);

    for (AActor* Actor : Made)
    {
        World->DestroyActor(Actor);
    }
    return true;
}
#endif
