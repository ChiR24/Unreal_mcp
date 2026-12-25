// McpDailyUndoBatchTests.cpp — the daily edits McpDailyUndoTests.cpp leaves out, each one step for Undo as well: batches of a
// Blueprint graph, a placed copy, shader code, a sound graph, a sequence and a modelled shape.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyUndo.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Channels/MovieSceneChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "LevelSequence.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrack.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoBatchesTest, "EngineWire.Daily.Undone.Batches", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoSoundsTest, "EngineWire.Daily.Undone.Sounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoSequencesTest, "EngineWire.Daily.Undone.Sequences", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoShapesTest, "EngineWire.Daily.Undone.Shapes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyUndoBatchesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"(
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "Charge" :variableType "Float" :defaultValue 2)
(blueprint.edit_scs :edit "modify" :blueprintPath made.blueprintPath :compile true :applyAndSave true :operations (list
  (obj :type "add_component" :componentName "Lamp" :componentClass "PointLightComponent" :properties (obj :Intensity 123))))
(control_actor.spawn :spawnKind "blueprint" :blueprintPath made.blueprintPath :actorName "DAILY_A" :location (list 0 0 300000))
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_custom_expression" :id "own" :outputType "Float1" :code "return 1;") (obj :edit "connect_nodes" :from "$own" :to "Main.Roughness")))
)"));
    const UBlueprint* Blueprint = Daily.Asset<UBlueprint>(TEXT("BP_"));
    UMaterial* Material = Daily.Asset<UMaterial>(TEXT("M_"));
    const auto Custom = [Material]() -> const UMaterialExpressionCustom*
    {
        for (const UMaterialExpression* Each : MCP_GET_MATERIAL_EXPRESSIONS(Material))
        {
            if (const UMaterialExpressionCustom* Found = Cast<UMaterialExpressionCustom>(Each)) return Found;
        }
        return nullptr;
    };
    if (Daily.bOff || !TestTrue(TEXT("a Blueprint, a copy of it and a material with code"), Blueprint && Daily.Actor<AActor>(TEXT("_A")) && Material && Custom()))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    const auto State = [&]
    {
        FString Said = McpDailyStateOf(*Blueprint);
        for (const TCHAR* End : {TEXT("_A"), TEXT("_B")})
        {
            const AActor* Copy = Daily.Actor<AActor>(End);
            const FNumericProperty* Charge = Copy ? FindFProperty<FNumericProperty>(Copy->GetClass(), TEXT("Charge")) : nullptr;
            Said += FString(End) + (Charge ? FString::Printf(TEXT(" holds %g; "), Charge->GetFloatingPointPropertyValue(Charge->ContainerPtrToValuePtr<void>(Copy))) : FString(Copy ? TEXT(" holds none; ") : TEXT(" none; ")));
        }
        return Said + TEXT("code ") + (Custom() ? Custom()->Code : FString(TEXT("none")));
    };
    const FString Code = FString::Printf(TEXT("(material.update_custom_expression :materialPath \"/Game/DAILY/M_DAILY\" :nodeId \"%s\" :code \"return 0.5;\")"), *Custom()->GetName());
    McpDailyUndoEach(Daily, {
        {TEXT("a batch of nodes"), TEXT(R"((blueprint.edit_graph :edit "batch" :blueprintPath "/Game/DAILY/BP_DAILY" :graphName "EventGraph" :operations (list (obj :edit "create_node" :id "say" :nodeType "CallFunction" :memberName "PrintString") (obj :edit "create_node" :id "again" :nodeType "CallFunction" :memberName "PrintString") (obj :edit "connect_pins" :fromNodeId "$say" :fromPinName "then" :toNodeId "$again" :toPinName "execute"))))")},
        {TEXT("a batch of members"), TEXT(R"((blueprint.edit_graph :edit "batch" :blueprintPath "/Game/DAILY/BP_DAILY" :operations (list (obj :edit "add_variable" :variableName "Lit" :variableType "Bool") (obj :edit "add_function" :functionName "Rows"))))")},
        {TEXT("a default"), TEXT(R"((blueprint.edit_variable :edit "set_default" :blueprintPath "/Game/DAILY/BP_DAILY" :propertyName "Charge" :propertyValue 4))")},
        {TEXT("a component's value"), TEXT(R"((blueprint.edit_scs :edit "set_property" :blueprintPath "/Game/DAILY/BP_DAILY" :componentName "Lamp" :propertyName "Intensity" :propertyValue 55))")},
        {TEXT("a copy's value"), TEXT(R"((control_actor.set_blueprint_variables :actorName "DAILY_A" :variables (obj :Charge 9)))")},
        {TEXT("a copy placed"), TEXT(R"((control_actor.spawn :spawnKind "blueprint" :blueprintPath "/Game/DAILY/BP_DAILY" :actorName "DAILY_B" :location (list 900 0 300000)))")},
        {TEXT("shader code"), *Code},
    }, State);
    return true;
}

bool FMcpDailyUndoSoundsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"(
(manage_audio.edit_metasound :edit "create" :assetPath "/Game/DAILY/MS_DAILY")
(manage_audio.edit_metasound :edit "batch" :assetPath "/Game/DAILY/MS_DAILY" :operations (list
  (obj :edit "add_input" :inputName "Pitch" :inputType "Float" :defaultValue 330)
  (obj :edit "add_node" :id "tone" :nodeClassName "UE.Sine.Audio")
  (obj :edit "connect" :sourceNodeId "Pitch" :sourceOutputName "Pitch" :targetNodeId "$tone" :targetInputName "Frequency")))
)"));
    if (Daily.bOff || !TestNotNull(TEXT("a MetaSound"), Daily.Asset<UObject>(TEXT("MS_"))))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    // The graph as the tool reads it: nodes, wires and the values typed in.
    const auto State = [&Daily] { return McpDailyRead(TEXT("manage_audio"), TEXT("get_metasound_graph"), TEXT("assetPath"), FString::Printf(TEXT("/Game/%s/MS_%s"), *Daily.Name, *Daily.Name)); };
    McpDailyUndoEach(Daily, {
        {TEXT("a value"), TEXT(R"((manage_audio.edit_metasound :edit "set_default" :assetPath "/Game/DAILY/MS_DAILY" :inputName "Pitch" :defaultValue 440))")},
        {TEXT("an input"), TEXT(R"((manage_audio.edit_metasound :edit "add_input" :assetPath "/Game/DAILY/MS_DAILY" :inputName "Loud" :inputType "Float" :defaultValue 1))")},
        {TEXT("two nodes and a wire"), TEXT(R"((manage_audio.edit_metasound :edit "batch" :assetPath "/Game/DAILY/MS_DAILY" :operations (list (obj :edit "add_node" :id "saw" :nodeClassName "UE.Saw.Audio") (obj :edit "add_node" :id "soft" :nodeType "gain") (obj :edit "connect" :from "$saw.Audio" :to "$soft.PrimaryOperand"))))")},
    }, State);
    return true;
}

bool FMcpDailyUndoSequencesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_B" :location (list 900 0 300000))
(sequence.create :name "SEQ_DAILY" :path "/Game/DAILY" :frameRate 30 :durationFrames 60)
(sequence.edit_sequence_bindings :edit "add_actor" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A")
(sequence.edit_sequence_tracks :edit "add_track" :path "/Game/DAILY/SEQ_DAILY" :trackType "transform" :actorName "DAILY_A")
(sequence.edit_sequence_tracks :edit "add_keyframe" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A" :property "Transform" :keys (list
  (obj :frame 0 :value (obj :location (obj :x 0 :y 0 :z 300000)))
  (obj :frame 60 :value (obj :location (obj :x 500 :y 0 :z 300000)))))
)"));
    const ULevelSequence* Sequence = Daily.Asset<ULevelSequence>(TEXT("SEQ_"));
    if (Daily.bOff || !TestTrue(TEXT("a sequence"), Sequence && Sequence->GetMovieScene()))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    // Every binding's tracks, each section with its range and the keys of each of its channels.
    const auto State = [Sequence]
    {
        FString Said;
        for (const FMovieSceneBinding& Binding : AsConst(*Sequence->GetMovieScene()).GetBindings())
        {
            Said += TEXT("bound:");
            for (const UMovieSceneTrack* Track : Binding.GetTracks())
            {
                for (const UMovieSceneSection* Section : Track->GetAllSections())
                {
                    const TRange<FFrameNumber> Range = Section->GetRange();
                    Said += FString::Printf(TEXT(" %s %d to %d keys"), *Track->GetClass()->GetName(), Range.HasLowerBound() ? Range.GetLowerBoundValue().Value : -1, Range.HasUpperBound() ? Range.GetUpperBoundValue().Value : -1);
                    for (const FMovieSceneChannelEntry& Entry : Section->GetChannelProxy().GetAllEntries())
                    {
                        for (const FMovieSceneChannel* Channel : Entry.GetChannels())
                        {
                            Said += FString::Printf(TEXT(" %d"), Channel->GetNumKeys());
                        }
                    }
                }
            }
            Said += TEXT("; ");
        }
        return Said;
    };
    McpDailyUndoEach(Daily, {
        {TEXT("a key"), TEXT(R"((sequence.edit_sequence_tracks :edit "add_keyframe" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A" :property "Transform" :keys (list (obj :frame 30 :value (obj :location (obj :x 250 :y 90 :z 300000))))))")},
        {TEXT("keys on a new track"), TEXT(R"((sequence.edit_sequence_tracks :edit "add_keyframe" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A" :property "Visibility" :keys (list (obj :frame 0 :value true) (obj :frame 30 :value false))))")},
        {TEXT("a section trimmed"), TEXT(R"((sequence.edit_sequence_tracks :edit "set_section" :path "/Game/DAILY/SEQ_DAILY" :trackName "Transform" :startFrame 10 :endFrame 50))")},
        {TEXT("another actor bound"), TEXT(R"((sequence.edit_sequence_bindings :edit "add_actor" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_B"))")},
    }, State);
    return true;
}

bool FMcpDailyUndoShapesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"((manage_geometry.create_primitive :primitive "sphere" :name "DAILY_A" :radius 100 :location (obj :x 0 :y 0 :z 300000)))"));
    if (Daily.bOff || !TestNotNull(TEXT("a shape"), Daily.Actor<AActor>(TEXT("_A"))))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    const auto State = [&Daily]
    {
        FString Said;
        for (const TCHAR* End : {TEXT("_A"), TEXT("_B")})
        {
            Said += FString(End) + TEXT(": ") + McpDailyRead(TEXT("manage_geometry"), TEXT("get_mesh_info"), TEXT("actorName"), Daily.Name + End) + TEXT("; ");
        }
        return Said;
    };
    McpDailyUndoEach(Daily, {
        {TEXT("another shape"), TEXT(R"((manage_geometry.create_primitive :primitive "box" :name "DAILY_B" :dimensions (obj :x 100 :y 100 :z 100) :location (obj :x 900 :y 0 :z 300000)))")},
        {TEXT("a shape simplified"), TEXT(R"((manage_geometry.optimize_mesh :optimization "simplify_mesh" :actorName "DAILY_A" :targetTriangleCount 100))")},
        {TEXT("its colours baked"), TEXT(R"((manage_geometry.edit_dynamic_mesh :edit "bake_vertex_colors" :actorName "DAILY_A" :aoRays 8))")},
    }, State);
    return true;
}
#endif
