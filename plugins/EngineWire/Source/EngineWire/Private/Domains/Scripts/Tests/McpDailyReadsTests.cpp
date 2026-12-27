// McpDailyReadsTests.cpp — the daily reads (McpDailyCallsTests.cpp) against known answers, and the two compilers most props are
// made with, which answer once they have worked in the background.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ReferenceSkeleton.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyReadsTest, "EngineWire.Daily.Reads", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyCompilersTest, "EngineWire.Daily.Compilers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyLeftOutTest, "EngineWire.Daily.LeftOut", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyExportsTest, "EngineWire.Daily.Exports", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyPicturesTest, "EngineWire.Daily.Pictures", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyMeshBonesTest, "EngineWire.Daily.MeshBones", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyReadsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Cube = Daily.Run(TEXT(R"(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000) :tags (list "DAILY"))
(let mesh (inspect.inspect_object :objectKind "mesh" :objectPath "/Engine/BasicShapes/Cube.Cube"))
(let tags (asset.inspect_asset :lookup "metadata" :assetPath "/Engine/BasicShapes/Cube"))
(let parts (inspect.get_components :actorName "DAILY_A"))
(let one (nth parts.components 0))
(let drawn (control_actor.get_component_property :actorName "DAILY_A" :componentName one.name :propertyName "StaticMesh"))
(let tagged (control_actor.find_by_tag :tag "DAILY"))
(let named (control_actor.find :findBy "name" :name "DAILY_A"))
(let at (control_actor.get_transform :actorName "DAILY_A"))
(let unsent (+ (len at.samples) (if at.judgeVerdict 1 0) (if at.success 0 1)))
(return (list mesh.materialSlotCount tags.tags.ApproxSize tags.tags.Triangles (len parts.components) drawn.value (len tagged.actors) (len named.actors) unsent))
)"));
    if (Daily.bOff)
    {
        return true;
    }
    const UStaticMesh* Drawn = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")); // twelve triangles or more, as the engine has it
    TestEqual(TEXT("a cube: one material, a metre wide, its triangles, drawn by one component, found by its tag and its name; what a reply leaves out is nothing"), Cube, FString::Printf(TEXT("1 100x100x100 %d 1 /Engine/BasicShapes/Cube.Cube 1 1 0"), Drawn ? Drawn->GetNumTriangles(0) : 0));
    const FString Look = Daily.Run(TEXT(R"(
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY" :shadingModel "Unlit")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_scalar_parameter" :id "glow" :parameterName "Glow" :defaultValue 2) (obj :edit "connect_nodes" :from "$glow" :to "Main.EmissiveColor")))
(material.create_material_instance :parentMaterial "/Game/DAILY/M_DAILY" :savePath "/Game/DAILY" :instances (list (obj :name "MI_DAILY")))
(let whole (material.get_material_info :info "material" :assetPath "/Game/DAILY/M_DAILY"))
(let glow (nth whole.parameters 0))
(let drawn (asset.export_graph_ir :assetPath "/Game/DAILY/M_DAILY"))
(let graph (nth drawn.graphs 0))
(let uses (asset.inspect_asset :lookup "dependencies" :assetPath "/Game/DAILY/MI_DAILY"))
(let bones (animation_physics.get_skeleton_info :info "bones" :skeletalMeshPath "/Engine/EngineMeshes/SkeletalCube.SkeletalCube"))
(return (list whole.nodeCount whole.shadingModel glow.name (> graph.edges 0) (nth uses.dependencies 0) (> (len bones.bones) 0)))
)"));
    TestEqual(TEXT("a material: its node, model and parameter, its graph, what its instance needs"), Look, FString::Printf(TEXT("1 Unlit Glow 1 /Game/%s/M_%s 1"), *Daily.Name, *Daily.Name));
    return true;
}

bool FMcpDailyCompilersTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    // A block with two holes through it (genus 2), and a capsule 20 cm thick and 60 long between its ends (108,909 cm3), its one end
    // painted; each in the materials it is sent.
    Daily->Start(TEXT(R"(
(let plain "/Engine/BasicShapes/BasicShapeMaterial")
(let block (manage_geometry.compile_hard_surface :outputPath "/Game/DAILY/SM_DAILY" :collision "none" :materials (list plain) :parts (list
  (obj :shape "box" :size (obj :x 120 :y 80 :z 40) :bevel 6)
  (obj :shape "cylinder" :op "subtract" :radius 8 :height 60 :location (obj :x -30 :y 0 :z 0) :count 2 :step (obj :x 60 :y 0 :z 0)))))
(let ball (manage_geometry.compile_sculpt :outputPath "/Game/DAILY/SC_DAILY" :collision "none" :resolution 60 :materials (list "" plain) :strokes (list
  (obj :op "add" :points (list (obj :x 0 :y 0 :z 0) (obj :x 0 :y 0 :z 60)) :radii (list 20 20))
  (obj :op "paint" :points (list (obj :x 0 :y 0 :z 80)) :radius 15 :material 1))))
(return (list block.verdict block.genus block.shells ball.verdict (> ball.volume 103000) (< ball.volume 113000)))
)"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        const FString Read = Daily->Finish();
        if (!Daily->bOff)
        {
            TestEqual(TEXT("both pass their proof, the block with its two holes, the capsule of its volume"), Read, FString(TEXT("pass 2 1 pass 1 1")));
            const UStaticMesh* Block = Daily->Asset<UStaticMesh>(TEXT("SM_"));
            const UStaticMesh* Ball = Daily->Asset<UStaticMesh>(TEXT("SC_"));
            const auto Holds = [](const UStaticMesh* Mesh, int32 Slot) { return Mesh && Mesh->GetMaterial(Slot) && Mesh->GetMaterial(Slot)->GetName() == TEXT("BasicShapeMaterial"); };
            TestTrue(TEXT("in the materials they were sent, by slot"), Holds(Block, 0) && Holds(Ball, 1) && !Holds(Ball, 0));
            TestTrue(TEXT("and both are meshes of their size"), Block && Ball && Block->GetBoundingBox().GetSize().Equals(FVector(120.0, 80.0, 40.0), 0.1) && Ball->GetBoundingBox().GetSize().Equals(FVector(40.0, 40.0, 100.0), 3.0));
        }
        return true;
    }));
    return true;
}

// A row reads as null where its reply left a field out that is declared (a ray that met nothing) or that another row has (the
// mesh of a component that is none); one no row has is a slip.
bool FMcpDailyLeftOutTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(let rays (inspect.raycast_world :rays (list (obj :start (obj :x 0 :y 0 :z 301000) :end (obj :x 0 :y 0 :z 299000)))))
(let miss (inspect.raycast_world :rays (list (obj :start (obj :x 9000 :y 0 :z 301000) :end (obj :x 9000 :y 0 :z 300500)))))
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_scs :edit "modify" :blueprintPath made.blueprintPath :compile true :applyAndSave true :operations (list
  (obj :type "add_component" :componentName "Shape" :componentClass "StaticMeshComponent" :meshPath "/Engine/BasicShapes/Cube.Cube")))
(let scs (blueprint.get_scs :blueprintPath made.blueprintPath))
(let bare (filter c scs.components (== c.staticMesh null)))
(let slip (try (map c scs.components c.staticMehs) "refused"))
(let graph (blueprint.inspect_graph :info "graph" :blueprintPath made.blueprintPath :graphName "EventGraph" :includePins true))
(let node (nth graph.nodes 0))
(let bound (filter p node.pins (not (== p.defaultValue null))))
(let worse (try (map p node.pins p.defaultValeu) "refused"))
(return (list (try rays.hits.0.actorName "none") (try miss.hits.0.actorName "none") (== miss.hits.0.location null) (len scs.components) (len bare) slip (> (len node.pins) 0) (len bound) worse))
)ew"));
    if (!Daily.bOff)
    {
        TestEqual(TEXT("the actor met, none met, and no place of it; two components, one bare; a slip; pins of an event, none with a default"), Read, Daily.Name + TEXT("_A none 1 2 1 refused 1 0 refused"));
    }
    return true;
}

// A mesh as a file: what its material works out is baked into textures of the size asked for, and with 0 into none.
bool FMcpDailyExportsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"ew(
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_texture_coordinate" :id "uv")
  (obj :edit "add_custom_expression" :id "stripes" :outputType "Float1" :code "return frac(UV.x * 5);" :inputs (list "UV"))
  (obj :edit "connect_nodes" :from "$uv" :to "$stripes.UV") (obj :edit "connect_nodes" :from "$stripes" :to "Main.BaseColor")))
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath "/Game/DAILY/SM_DAILY")
(asset.process_asset :process "mesh_materials" :assetPath "/Game/DAILY/SM_DAILY" :materials (list (obj :slot 0 :materialPath "/Game/DAILY/M_DAILY")))
(let out (map size (list 0 128 1024) (let one (asset.export_mesh :assetPath "/Game/DAILY/SM_DAILY" :outputPath (+ "Saved/DAILY_" size ".glb") :bakeSize size)) one.bytes))
(let none (try (asset.export_mesh :assetPath "/Game/DAILY/SM_DAILY" :outputPath "Saved/DAILY.obj" :bakeSize 128) (obj :bytes 0)))
(let bare (asset.export_mesh :assetPath "/Game/DAILY/SM_DAILY" :outputPath "Saved/DAILY_0.glb" :bakeSize 0))
(return (list (nth out 0) (nth out 1) (nth out 2) none.bytes (if (contains bare.message "Not baked, as bakeSize 0 asks") 1 0)))
)ew"), {TEXT("asset.process_asset")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        TArray<FString> Bytes;
        Daily->Finish().ParseIntoArrayWS(Bytes);
        FDateTime Last(0);
        for (const int32 Size : {0, 128, 1024})
        {
            const FString File = FPaths::ProjectSavedDir() / FString::Printf(TEXT("%s_%d.glb"), *Daily->Name, Size);
            const FDateTime At = IFileManager::Get().GetTimeStamp(*File);
            AddInfo(FString::Printf(TEXT("%d: %lld bytes, %.2f s after the one before"), Size, IFileManager::Get().FileSize(*File), Last.GetTicks() > 0 ? (At - Last).GetTotalSeconds() : 0.0));
            Last = At;
            IFileManager::Get().Delete(*File, false, true, true);
        }
        if (!Daily->bOff && TestEqual(TEXT("three files, and none with a size for obj"), Bytes.Num(), 5))
        {
            // An editor that draws nothing bakes nothing.
            const bool bDraws = FApp::CanEverRender();
            const double None = FCString::Atod(*Bytes[0]), Small = FCString::Atod(*Bytes[1]), Large = FCString::Atod(*Bytes[2]);
            TestTrue(TEXT("each larger than the one before, where textures are baked"), None > 500.0 && (bDraws ? None < Small && Small < Large : None == Small && Small == Large));
            TestEqual(TEXT("bakeSize is refused for obj"), Bytes[3], FString(TEXT("0")));
            TestTrue(TEXT("what bakeSize 0 leaves out is said, once, in the message"), !bDraws || Bytes[4] == TEXT("1"));
        }
        return true;
    }));
    return true;
}

// A picture of one asset as a file, at the size asked for; an editor that draws nothing says so and leaves no file.
bool FMcpDailyPicturesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString File = FPaths::ProjectSavedDir() / Daily.Name + TEXT(".png");
    const FString Read = Daily.Run(TEXT(R"((let shot (try (asset.process_asset :process "thumbnail" :assetPath "/Engine/BasicShapes/Cube" :width 64 :height 48 :outputPath "Saved/DAILY.png") (obj :width 0 :height 0)))
(return (list shot.width shot.height)))"), {TEXT("asset.process_asset")});
    if (Daily.bOff)
    {
        return true;
    }
    const bool bDraws = FApp::CanEverRender();
    TestEqual(TEXT("the size asked for, where the editor draws"), Read, FString(bDraws ? TEXT("64 48") : TEXT("0 0")));
    TArray<uint8> Png; // its width and height stand at 16 and 20, the highest byte first
    const bool bFile = FFileHelper::LoadFileToArray(Png, *File, FILEREAD_Silent);
    TestTrue(TEXT("a PNG of it, or no file where it does not"), bDraws ? bFile && Png.Num() > 24 && Png[1] == 'P' && Png[19] == 64 && Png[23] == 48 : !bFile);
    IFileManager::Get().Delete(*File, false, true, true);
    return true;
}

// A mesh is asked for its own bones: its skeleton keeps those of every mesh merged into it, so right after a reimport the list
// held bones the mesh no longer had.
bool FMcpDailyMeshBonesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/EngineMeshes/SkeletalCube" :destinationPath "/Game/DAILY/SK_DAILY")
(return 1))"));
    USkeletalMesh* Mesh = Daily.bOff ? nullptr : Daily.Asset<USkeletalMesh>(TEXT("SK_"));
    if (Daily.bOff || !TestNotNull(TEXT("a mesh of its own"), Mesh))
    {
        return true;
    }
    FReferenceSkeleton Bones = Mesh->GetRefSkeleton();
    {
        FReferenceSkeletonModifier Modifier(Bones, nullptr);
        Modifier.Add(FMeshBoneInfo(TEXT("Reimported"), TEXT("Reimported"), 0), FTransform::Identity);
    }
    Mesh->SetRefSkeleton(Bones);
    TestEqual(TEXT("one bone more than its skeleton has, by its name"), Daily.Run(TEXT(R"((let own (animation_physics.get_skeleton_info :info "bones" :skeletalMeshPath "/Game/DAILY/SK_DAILY"))
(let all (animation_physics.get_skeleton_info :info "bones" :skeletonPath "/Engine/EngineMeshes/SkeletalCube_Skeleton"))
(return (list (- own.count all.count) (nth own.bones (- own.count 1)).name)))")), FString(TEXT("1 Reimported")));
    return true;
}
#endif
