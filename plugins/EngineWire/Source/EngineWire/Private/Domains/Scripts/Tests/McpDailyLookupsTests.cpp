// McpDailyLookupsTests.cpp — the lookups of a working day the other daily tests leave out: a Blueprint compiled and searched for
// who sets a variable, a node, an actor's parts, place and text, a material's graph, a sequence's tracks and a save game.

#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyLookupsTest, "EngineWire.Daily.Lookups", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailySavesTest, "EngineWire.Daily.Saves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyLookupsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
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
(return (list graph.nodeCount graph.parameterCount knob.type (len rows.tracks)))
)ew"));
    TestEqual(TEXT("a material of one node, a parameter; a sequence of one track"), Looked, FString(TEXT("1 1 MaterialExpressionScalarParameter 1")));
    return true;
}

bool FMcpDailySavesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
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
