// McpDailyGroundTests.cpp — the calls that shape a terrain, give things bodies and paint a texture, sent as a client sends them:
// a file of another size is refused, a body nothing can move is told, and an edge that is to meet the other does.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshActor.h"
#include "Engine/Texture2D.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyHeightsTest, "EngineWire.Daily.Heights", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyBodiesTest, "EngineWire.Daily.Bodies", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailySeamsTest, "EngineWire.Daily.Seams", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyHeightsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(let file "Saved/Heightmaps/DAILY.raw")
(build_environment.create_landscape :kind "landscape" :name "DAILY_A" :componentCount (obj :x 1 :y 1 :z 1) :quadsPerSection 7 :sectionsPerComponent 1 :location (obj :x 0 :y 0 :z 200000))
(let out (build_environment.export_heightmap :landscapeName "DAILY_A" :outputPath file))
(let half (try (build_environment.edit_landscape :edit "import_heightmap" :landscapeName "DAILY_A" :heightmapPath file :region (obj :minX 0 :minY 0 :maxX 3 :maxY 7)) "refused"))
(let whole (build_environment.edit_landscape :edit "import_heightmap" :landscapeName "DAILY_A" :heightmapPath file))
(return (list out.sampleCount half whole.sampleCount))
)ew"));
    IFileManager::Get().Delete(*FString::Printf(TEXT("%sHeightmaps/%s.raw"), *FPaths::ProjectSavedDir(), *Daily.Name));
    if (!Daily.bOff)
    {
        TestEqual(TEXT("8 by 8 heights out, too many for half of it, and in again"), Read, FString(TEXT("64 refused 64")));
    }
    return true;
}

bool FMcpDailyBodiesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(control_actor.set_actor_collision :actorName "DAILY_A" :profile "OverlapAll")
(let ghost (try (animation_physics.setup_physics_simulation :actorName "DAILY_A") "refused"))
(control_actor.set_actor_collision :actorName "DAILY_A" :profile "PhysicsActor")
(let crate (animation_physics.setup_physics_simulation :actorName "DAILY_A" :massKg 12))
(manage_geometry.create_primitive :primitive "box" :name "DAILY_B" :dimensions (obj :x 100 :y 100 :z 100) :location (obj :x 500 :y 0 :z 300000))
(let corner (try (manage_geometry.edit_dynamic_mesh :edit "set_uvs" :actorName "DAILY_B" :vertexIndex 5000 :u 0.5 :v 0.5 :uvChannel 3) "refused"))
(let hull (manage_geometry.configure_mesh_collision :collisionOp "generate" :collisionType "box" :actorName "DAILY_B"))
(return (list ghost crate.massKg corner hull.shapeCount))
)ew"));
    ADynamicMeshActor* Box = Daily.Actor<ADynamicMeshActor>(TEXT("_B"));
    if (Daily.bOff || !TestNotNull(TEXT("a modelled box"), Box))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("what only overlaps cannot fall, a crate can; a corner the box lacks is refused; one shape"), Read, FString(TEXT("refused 12 refused 1")));
    UDynamicMesh* Mesh = Box->GetDynamicMeshComponent()->GetDynamicMesh();
    int32 Layers = 0;
    Mesh->ProcessMesh([&Layers](const UE::Geometry::FDynamicMesh3& Read) { Layers = Read.HasAttributes() ? Read.Attributes()->NumUVLayers() : 0; });
    TestTrue(TEXT("the refused corner left no UV channel behind"), Layers < 4);
    Mesh->Reset();
    TestEqual(TEXT("an empty mesh has nothing to make collision from"),
              Daily.Run(TEXT(R"((return (list (try (manage_geometry.configure_mesh_collision :collisionOp "generate" :actorName "DAILY_B") "refused"))))")), FString(TEXT("refused")));
    return true;
}

// Seamless at a scale that is no whole number too: the last column goes on into the first as each other one into its next.
bool FMcpDailySeamsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"((texture.create_texture :kind "noise" :name "T_DAILY" :path "/Game/DAILY" :width 64 :height 64 :scale 2.5 :octaves 1 :seamless true))"), {TEXT("texture.create_texture")});
    UTexture2D* Noise = Daily.Asset<UTexture2D>(TEXT("T_"));
    TArray64<uint8> Pixels;
    if (Daily.bOff || !TestTrue(TEXT("a noise of 64 by 64"), Noise && Noise->Source.GetMipData(Pixels, 0) && Pixels.Num() == 64 * 64 * 4))
    {
        return Daily.bOff;
    }
    int32 Inside = 0, Across = 0;
    for (int32 Y = 0; Y < 64; ++Y)
    {
        for (int32 X = 0; X < 64; ++X)
        {
            const int32 Step = FMath::Abs(int32(Pixels[(Y * 64 + (X + 1) % 64) * 4]) - int32(Pixels[(Y * 64 + X) * 4]));
            (X == 63 ? Across : Inside) = FMath::Max(X == 63 ? Across : Inside, Step);
        }
    }
    TestTrue(FString::Printf(TEXT("the greatest step at the edge is %d of 255, inside %d"), Across, Inside), Inside > 0 && Across <= Inside + 2);
    return true;
}
#endif
