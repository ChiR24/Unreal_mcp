// McpDailyLookupsTests.cpp — the lookups of a working day the other daily tests leave out: a Blueprint compiled and searched for
// who sets a variable, a node, an actor's parts, place and text, a material's graph, a sequence's tracks and a save game.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyLookupsTest, "EngineWire.Daily.Lookups", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailySavesTest, "EngineWire.Daily.Saves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyShaderTest, "EngineWire.Daily.ShaderEdits", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyAcceptedTest, "EngineWire.Daily.Accepted", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyLookupsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "Charge" :variableType "Float" :defaultValue 2)
(blueprint.edit_scs :edit "modify" :blueprintPath made.blueprintPath :compile true :applyAndSave true :operations (list
  (obj :type "add_component" :componentName "Shape" :componentClass "StaticMeshComponent" :meshPath "/Engine/BasicShapes/Cube.Cube")))
(blueprint.write_graph_from_code :blueprintPath made.blueprintPath :code "(event EventBeginPlay (Variables|Default|SetCharge (+ (Variables|Default|GetCharge) 1.0)))")
(let built (blueprint.compile :blueprintPath made.blueprintPath :saveAfterCompile true))
(let uses (blueprint.slice_variable :blueprintPath made.blueprintPath :variable "Charge" :scope "/Game/DAILY"))
(let setter (nth uses.writers 0))
(let node (blueprint.inspect_graph :info "node" :blueprintPath made.blueprintPath :graphName "EventGraph" :nodeId setter.nodeId))
(control_actor.spawn :spawnKind "blueprint" :blueprintPath made.blueprintPath :actorName "DAILY_A" :location (list 0 300 300000))
(inspect.set_component_property :actorName "DAILY_A" :componentName "Shape" :properties (obj :OverrideMaterials (list "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
(let parts (control_actor.get_components :actorName "DAILY_A"))
(let place (control_actor.get_transform :actorName "DAILY_A"))
(let text (inspect.query_object :lookup "export" :actorName "DAILY_A"))
(return (list built.compiled uses.writerCount uses.readerCount node.nodeTitle (len parts.components) place.location.y text.format))
)ew"));
    const AActor* Actor = Daily.bOff ? nullptr : Daily.Actor<AActor>(TEXT("_A"));
    const UStaticMeshComponent* Shape = Actor ? Actor->FindComponentByClass<UStaticMeshComponent>() : nullptr;
    if (Daily.bOff || !TestNotNull(TEXT("a copy with its shape"), Shape))
    {
        return Daily.bOff;
    }
    // Three parts: the root, the shape, and the sprite the editor draws at a bare root.
    TestEqual(TEXT("compiled; one node sets it and one reads it; the setter's title; the copy's parts, place and text"), Read, FString(TEXT("1 1 1 Set Charge 3 300 T3D")));
    TestEqual(TEXT("the copy wears the material it was given"), GetNameSafe(Shape->GetMaterial(0)), FString(TEXT("BasicShapeMaterial")));

    const FString Looked = Daily.Run(TEXT(R"ew(
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_scalar_parameter" :id "glow" :parameterName "Glow" :defaultValue 2) (obj :edit "connect_nodes" :from "$glow" :to "Main.EmissiveColor")))
(let graph (asset.query_asset :lookup "graph" :assetPath "/Game/DAILY/M_DAILY"))
(let knob (material.get_material_info :info "node_properties" :assetPath "/Game/DAILY/M_DAILY" :nodeId "MaterialExpressionScalarParameter_0"))
(sequence.create :name "SEQ_DAILY" :path "/Game/DAILY" :frameRate 30 :durationFrames 60)
(sequence.edit_sequence_bindings :edit "add_actor" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A")
(sequence.edit_sequence_tracks :edit "add_track" :path "/Game/DAILY/SEQ_DAILY" :trackType "transform" :actorName "DAILY_A")
(let rows (sequence.get_properties :info "tracks" :path "/Game/DAILY/SEQ_DAILY"))
(let seen (asset.thumbnail_sheet :assetPaths (list "/Engine/BasicShapes/Sphere" "/Engine/BasicShapes/Cube") :keepFile false))
(let none (try (asset.thumbnail_sheet :assetPaths (list "/Engine/BasicShapes/Cube" "/Game/DAILY/M_NONE") :keepFile false) (obj :total "refused")))
(return (list graph.nodeCount graph.parameterCount knob.type (len rows.tracks) seen.total seen.assets.0.assetPath seen.assets.1.class none.total))
)ew"));
    TestEqual(TEXT("a material of one node, a parameter; a sequence of one track; a sheet of the assets named, in their order"), Looked,
              FString(TEXT("1 1 MaterialExpressionScalarParameter 1 2 /Engine/BasicShapes/Sphere StaticMesh refused")));
    return true;
}

bool FMcpDailyShaderTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(let made (material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_custom_expression" :id "skin" :outputType "Float3" :code "float a = 0.25; float b = 0.25; return float3(a, b, 1.0);")
  (obj :edit "connect_nodes" :from "$skin" :to "Main.BaseColor"))))
(let skin (material.update_custom_expression :materialPath "/Game/DAILY/M_DAILY" :nodeId made.nodeIds.skin :edits (list (obj :find "b = 0.25" :replaceWith "b = 0.5") (obj :find "float3(a, b" :replaceWith "float3(b, a"))))
(let twice (try (material.update_custom_expression :materialPath "/Game/DAILY/M_DAILY" :nodeId made.nodeIds.skin :edits (list (obj :find "1.0" :replaceWith "0.9") (obj :find "float " :replaceWith "half "))) "refused"))
(let none (try (material.update_custom_expression :materialPath "/Game/DAILY/M_DAILY" :nodeId made.nodeIds.skin :edits (list (obj :find "c = 1" :replaceWith "c = 2"))) "refused"))
(let step (material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list (obj :edit "update_custom_expression" :nodeId made.nodeIds.skin :edits (list (obj :find ", 1.0)" :replaceWith ", 0.75)"))))))
(return (list skin.compiled skin.saved twice none step.compiled))
)ew"));
    const UMaterial* Material = Daily.bOff ? nullptr : Daily.Asset<UMaterial>(TEXT("M_"));
    if (Daily.bOff || !TestNotNull(TEXT("the material"), Material))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("two places changed; one that stands three times and one that stands nowhere refused; a third in a batch"), Read, FString(TEXT("1 1 refused refused 1")));
    const auto& Nodes = MCP_GET_MATERIAL_EXPRESSIONS(Material);
    const UMaterialExpressionCustom* Skin = Nodes.Num() > 0 ? Cast<UMaterialExpressionCustom>(Nodes[0]) : nullptr;
    TestEqual(TEXT("the rest of the code is as it was, a refused call's first edit too"), Skin ? Skin->Code : FString(), FString(TEXT("float a = 0.25; float b = 0.5; return float3(b, a, 0.75);")));
    return true;
}

bool FMcpDailyAcceptedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "batch" :actors (list
  (obj :actorName "DAILY_A" :meshPath "/Engine/BasicShapes/Cube.Cube" :location (list 0 0 500000)) (obj :actorName "DAILY_B" :meshPath "/Engine/BasicShapes/Cube.Cube" :location (list 500 0 500000))
  (obj :actorName "DAILY_P" :meshPath "/Engine/BasicShapes/Cube.Cube" :location (list 900 0 500000))))
(let on (control_actor.add_tag :actorNames (list "DAILY_A" "DAILY_B" "DAILY_X") :tag "mcp.placement.ok"))
(let kept (control_actor.audit_placement :nameFilter "DAILY_" :kinds (list "unsupported")))
(let off (control_actor.add_tag :tagOp "remove" :actorNames (list "DAILY_A" "DAILY_B" "DAILY_P") :tag "mcp.placement.ok"))
(let after (control_actor.audit_placement :nameFilter "DAILY_" :kinds (list "unsupported")))
(return (list on.taggedCount (len on.missing) kept.examined kept.acceptedByTag kept.flagged off.untaggedCount after.acceptedByTag after.flagged))
)ew"));
    if (!Daily.bOff)
    {
        TestEqual(TEXT("two tagged, one unknown; three looked at, two kept out, the third in mid-air; the tag off two, then all three in mid-air"),
                  Read, FString(TEXT("2 1 3 2 1 2 0 3")));
        // Two cubes 40 into a floor, their tops in one plane over 40 x 100: the plane weighs more than the 40.
        TestEqual(TEXT("both are found by an audit for sunk ones, and a trial of parting them leaves none"), Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "batch" :actors (list (obj :actorName "DAILY_Q" :meshPath "/Engine/BasicShapes/Cube.Cube" :location (list 0 0 499930) :scale (list 40 40 0.2))))
(control_actor.set_transform :actorName "DAILY_A" :location (list 0 0 499950))
(control_actor.set_transform :actorName "DAILY_B" :location (list 60 0 499950))
(let sunk (control_actor.audit_placement :nameFilter "DAILY_" :kinds (list "sunk")))
(let plan (control_actor.fix_coplanar :nameFilter "DAILY_" :dryRun true))
(return (list sunk.flagged plan.pairsFound (> (len plan.moved) 0) plan.actorsMoved plan.remainingPairs))
)ew")), FString(TEXT("2 1 1 0 0")));
        // The same said another way: a folder as path, a place as a list, a shader's inputs by their names alone. And one of three
        // Blueprints named _A, _B and _C, which is itself and no class of a BP_DAILY.
        TestEqual(TEXT("a Blueprint in its folder, a light at its place, a shader node with its input wired"), Daily.Run(TEXT(R"ew(
(let third (blueprint.create :name "ROW_DAILY_C" :path "/Game/DAILY" :parentClass "Actor"))
(inspect.inspect_class :className "/Game/DAILY/ROW_DAILY_C")
(blueprint.create :name "ROW_DAILY_D" :path "/Game/DAILY" :parentClass "/Game/DAILY/ROW_DAILY_C")
(let made (blueprint.create :name "BP_DAILY" :path "/Game/DAILY" :parentClass "Actor"))
(manage_level.create_light :lightType "point" :name "DAILY_S" :location (list 10 20 500300) :rotation (list 0 45 0))
(let at (control_actor.get_transform :actorName "DAILY_S"))
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_scalar_parameter" :id "glow" :parameterName "Glow" :defaultValue 2)
  (obj :edit "add_custom_expression" :id "skin" :outputType "Float1" :code "return Tint;" :inputs (list "Tint"))
  (obj :edit "connect_nodes" :from "$glow" :to "$skin.Tint") (obj :edit "connect_nodes" :from "$skin" :to "Main.EmissiveColor")))
(let graph (asset.query_asset :lookup "graph" :assetPath "/Game/DAILY/M_DAILY"))
(return (list (== made.blueprintPath "/Game/DAILY/BP_DAILY") at.location.x at.location.y at.location.z at.rotation.yaw graph.nodeCount))
)ew")), FString(TEXT("1 10 20 500300 45 2")));
        // What to look for by another word than the action's, a mesh for its path, the fields of an object counted, and more rows
        // than a page holds. A list keeps one class by the name a search has for it, and by another.
        TestEqual(TEXT("five by their name with a property each, one of the mesh by its label, one function, a place of three, three meshes alone, one looked over by its asset path, one function asked for by the action's old name, and the one light among lights and notes"), Daily.Run(TEXT(R"ew(
(let named (control_actor.list :query "DAILY_" :propertyNames (list "bHidden")))
(let shaped (control_actor.find_by_mesh :mesh "/Engine/BasicShapes/Cube.Cube" :limit 200))
(let found (blueprint.inspect_graph :info "functions" :search "print string" :limit 1))
(let old (blueprint.inspect_graph :info "find_functions" :words "print string" :limit 1))
(let cones (asset.query_asset :query "search" :searchText "Cone" :packagePaths (list "/Engine/BasicShapes")))
(let kinds (blueprint.list_node_types :query "Fog Cutoff"))
(let first (nth named.actors 0))
(let page (asset.list :path "/Engine/BasicShapes" :limit 5000))
(let meshes (asset.list :path "/Engine/BasicShapes" :classFilter "StaticMesh" :limit 3))
(let whole (inspect.check_mesh :assetPath "/Engine/BasicShapes/Cube.Cube"))
(return (list (len (filter a named.actors (> (len a.properties) 0))) (len (filter a shaped.actors (== a.label "DAILY_B"))) (len found.functions) (len first.location) (> (len page.assets) 4)
    (len (filter a meshes.assets (contains a.class "StaticMesh"))) (< meshes.totalCount page.totalCount) whole.success (len old.functions)
    (len (control_actor.list :query "DAILY_" :classNames (list "Light" "Note")).actors)))
)ew")), FString(TEXT("5 1 1 3 1 3 1 1 1 1")));
        // Past the cubes on the floor a line and a bead go free; a wider ball, and a rod that reaches down beside them, are stopped.
        // A bead that goes nowhere tells whether there is room where it is.
        TestEqual(TEXT("a body moved along a line is stopped where it does not fit"), Daily.Run(TEXT(R"ew(
(let beside (list (obj :start (list -300 60 499985) :end (list 500 60 499985))))
(let above (list (obj :start (list -300 0 500050) :end (list 500 0 500050))))
(let rod (inspect.raycast_world :rays above :radius 5 :halfHeight 100))
(let within (inspect.raycast_world :start (list 0 0 499980) :end (list 0 0 499980) :radius 5))
(return (list (inspect.raycast_world :rays beside).hitCount (inspect.raycast_world :rays beside :radius 20).hitCount
    (inspect.raycast_world :rays above :radius 5).hitCount rod.hitCount (round (nth rod.hits 0).center.x)
    (try (inspect.raycast_world :rays above :halfHeight 100).hitCount "no radius")
    (nth within.hits 0).startedInside (inspect.raycast_world :start (list 0 0 500050) :end (list 0 0 500050) :radius 5).hitCount))
)ew")), FString(TEXT("0 1 0 1 -55 no radius 1 0")));
        TestEqual(TEXT("a material and a mesh by their full path, a component named beside its property, one line without a list and its ends as lists, a camera's own property and its lens's at its spawn"), Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.CameraActor" :actorName "DAILY_E" :location (list 0 3000 500000) :properties (obj :AutoActivateForPlayer "Player0" :bVisible false :CameraComponent.FieldOfView 50))
(let wide (inspect.get_property :actorName "DAILY_E" :componentName "CameraComponent" :propertyName "FieldOfView").value)
(let whose (inspect.get_property :actorName "DAILY_E" :propertyName "AutoActivateForPlayer").value)
(let seen (inspect.get_property :actorName "DAILY_E" :componentName "SceneComponent" :propertyName "bVisible").value)
(material.create_material :materialPath "/Game/DAILY/M_DAILY_2" :twoSided true)
(material.set_material_property :materialProperty "blend_mode" :materialPath "/Game/DAILY/M_DAILY_2" :blendMode "Masked")
(let cube (inspect.inspect_object :objectKind "mesh" :meshPath "/Engine/BasicShapes/Cube.Cube"))
(blueprint.edit_scs :edit "modify" :blueprintPath "/Game/DAILY/BP_DAILY" :compile true :applyAndSave true :operations (list (obj :type "add_component" :componentName "Shape" :componentClass "StaticMeshComponent")))
(inspect.set_property :blueprintPath "/Game/DAILY/BP_DAILY" :componentName "Shape" :propertyName "BoundsScale" :value 3)
(let own (inspect.get_property :blueprintPath "/Game/DAILY/BP_DAILY" :componentName "Shape" :propertyNames (list "BoundsScale" "Shape.CachedMaxDrawDistance")).properties)
(let down (nth (inspect.raycast_world :start (list 100 0 500200) :end (list 100 0 499900)).hits 0))
(return (list (asset.query_asset :lookup "exists" :assetPath "/Game/DAILY/M_DAILY_2").exists cube.materialSlotCount own.0.value (len own) (== down.actorName "DAILY_B") (round down.location.z) (contains (str whose) "Player0") seen wide))
)ew")), FString(TEXT("1 1 3 2 1 500000 1 0 50")));
    }
    return true;
}

bool FMcpDailySavesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(let made (blueprint.create :name "BS_DAILY" :savePath "/Game/DAILY" :parentClass "SaveGame"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "Best" :variableType "Integer" :defaultValue 1)
(let first (system_control.edit_save_game :slotName "DAILY" :saveGameClass "/Game/DAILY/BS_DAILY.BS_DAILY_C" :properties (obj :Best 7)))
(let slot (system_control.list_save_games :slotName "DAILY"))
(let again (system_control.edit_save_game :slotName "DAILY" :properties (obj :Best 9)))
(return (list first.created slot.properties.Best again.created again.properties.Best))
)ew"), {TEXT("system_control.edit_save_game")});
    if (Daily.bOff)
    {
        return true;
    }
    TestEqual(TEXT("a slot made with a value, read, and changed"), Read, FString(TEXT("1 7 0 9")));
    TestTrue(TEXT("the game finds it"), UGameplayStatics::DoesSaveGameExist(Daily.Name, 0));
    const FString Gone = Daily.Run(TEXT(R"ew((let gone (system_control.edit_save_game :slotName "DAILY" :deleteSlot true))
(return (list gone.deleted)))ew"), {TEXT("system_control.edit_save_game")});
    TestTrue(TEXT("deleted, it is gone"), Gone == TEXT("1") && !UGameplayStatics::DoesSaveGameExist(Daily.Name, 0));
    return true;
}
#endif
