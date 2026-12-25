// McpGeometryCollisionTests.cpp — collision that comes out with no shape is refused, not answered as generated; holes are told
// as they were found.

#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT && MCP_HAS_GEOMETRY_SCRIPT_COLLISION
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCollisionShapesTest, "EngineWire.Geometry.CollisionShapes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHolesTest, "EngineWire.Geometry.HolesTold", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCollisionShapesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Full = Daily.Run(TEXT(R"ew(
(manage_geometry.create_primitive :primitive "box" :name "DAILY_A" :dimensions (obj :x 100 :y 100 :z 100) :location (obj :x 0 :y 0 :z 300000))
(let made (manage_geometry.configure_mesh_collision :collisionOp "generate" :actorName "DAILY_A" :collisionType "box"))
(return (list made.shapeCount))
)ew"));
    ADynamicMeshActor* Box = Daily.Actor<ADynamicMeshActor>(TEXT("_A"));
    if (Daily.bOff || !TestNotNull(TEXT("a box"), Box))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("a box gets its one shape"), Full, FString(TEXT("1")));
    Box->GetDynamicMeshComponent()->GetDynamicMesh()->Reset();
    Daily.bStops = true;
    TestTrue(TEXT("a mesh with no triangles is told so"),
             Daily.Run(TEXT(R"((manage_geometry.configure_mesh_collision :collisionOp "generate" :actorName "DAILY_A" :collisionType "box"))")).Contains(TEXT("no triangles")));
    TestEqual(TEXT("with its own code"), Daily.ErrorCode, FString(TEXT("NO_COLLISION_SHAPES")));
    return true;
}

// "Holes filled" was the answer also where there was none.
bool FMcpHolesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Told = Daily.Run(TEXT(R"ew(
(manage_geometry.create_primitive :primitive "box" :name "DAILY_A" :dimensions (obj :x 100 :y 100 :z 100) :location (obj :x 0 :y 0 :z 300000))
(let whole (manage_geometry.optimize_mesh :optimization "fill_holes" :actorName "DAILY_A"))
(manage_geometry.edit_dynamic_mesh :edit "delete_triangles" :actorName "DAILY_A" :triangleIndices (list 0))
(let open (manage_geometry.optimize_mesh :optimization "fill_holes" :actorName "DAILY_A"))
(return (list whole.message open.message))
)ew"));
    if (!Daily.bOff)
    {
        TestEqual(TEXT("a whole box, then one that misses a triangle"), Told, FString(TEXT("The mesh has no holes 1 hole(s) filled")));
    }
    return true;
}
#endif
