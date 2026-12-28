// McpDailyAssetsTests.cpp — the daily calls (McpDailyCallsTests.cpp) for a sound, a widget and a sequence.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "WidgetBlueprint.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailySoundsTest, "EngineWire.Daily.Sounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyWidgetsTest, "EngineWire.Daily.Widgets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailySequencesTest, "EngineWire.Daily.Sequences", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailySoundsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(manage_audio.edit_metasound :edit "create" :assetPath "/Game/DAILY/MS_DAILY")
(let before (manage_audio.get_metasound_graph :assetPath "/Game/DAILY/MS_DAILY"))
(manage_audio.edit_metasound :edit "batch" :assetPath "/Game/DAILY/MS_DAILY" :operations (list
  (obj :edit "add_input" :inputName "Pitch" :inputType "Float" :defaultValue 330)
  (obj :edit "add_node" :id "tone" :nodeClassName "UE.Sine.Audio")
  (obj :edit "add_node" :id "soft" :nodeType "gain")
  (obj :edit "set_default" :nodeId "$soft" :inputName "AdditionalOperands" :defaultValue 0.3)
  (obj :edit "connect" :sourceNodeId "Pitch" :sourceOutputName "Pitch" :targetNodeId "$tone" :targetInputName "Frequency")
  (obj :edit "connect" :from "$tone.Audio" :to "$soft.PrimaryOperand")
  (obj :edit "connect" :from "$soft.Out" :targetNodeId "Out Mono")))
(manage_audio.edit_metasound :edit "set_default" :assetPath "/Game/DAILY/MS_DAILY" :inputName "Pitch" :defaultValue 440)
(let after (manage_audio.get_metasound_graph :assetPath "/Game/DAILY/MS_DAILY"))
(let kinds (manage_audio.list_metasound_nodes :filter "UE.Sine.Audio" :includePins true))
(return (list (- after.nodeCount before.nodeCount) (- after.edgeCount before.edgeCount) (> (len kinds.nodeClasses) 0)))
)"));
    const UObject* Sound = Daily.Asset<UObject>(TEXT("MS_"));
    if (Daily.bOff || !TestTrue(TEXT("a MetaSound is there"), Sound && Sound->GetClass()->GetName() == TEXT("MetaSoundSource")))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("an input, a tone and its gain, three wires"), Read, FString(TEXT("3 3 1")));
    return true;
}

bool FMcpDailyWidgetsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(blueprint.edit_widget_blueprint :edit "create" :widgetPath "/Game/DAILY/WBP_DAILY")
(let tree (blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :tree (obj :type "CanvasPanel" :name "Root" :children (list
  (obj :type "VerticalBox" :name "Column" :slot (obj :anchors (list 0.5 1 0.5 1) :alignment (list 0.5 1) :position (list 0 -40) :autoSize true) :children (list
    (obj :type "TextBlock" :name "Word" :text "READY" :fontSize 46 :slot (obj :hAlign "center"))
    (obj :type "Border" :name "Plank" :children (list (obj :type "TextBlock" :name "Key" :text "D" :slot (obj :padding (list 15 14 15 20)))))
    (obj :type "Button" :name "Go")))))))
(blueprint.edit_widget_blueprint :edit "rename_widget" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :newName "Title")
(let info (blueprint.get_widget_info :widgetPath "/Game/DAILY/WBP_DAILY"))
(return (list tree.widgetCount info.widgetInfo.rootWidget (len info.widgetInfo.slots)))
)"));
    const UWidgetBlueprint* Widget = Daily.Asset<UWidgetBlueprint>(TEXT("WBP_"));
    if (Daily.bOff || !TestTrue(TEXT("a Widget Blueprint is there"), Widget && Widget->WidgetTree))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("six widgets, the root one of them"), Read, FString(TEXT("6 Root 6")));
    const UTextBlock* Title = Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("Title")));
    TestTrue(TEXT("the text goes by its new name, as large as asked"), Title && Title->GetText().ToString() == TEXT("READY") && McpTextBlockFont(Title).Size == 46 && !Widget->WidgetTree->FindWidget(TEXT("Word")));
    const UBorder* Plank = Cast<UBorder>(Widget->WidgetTree->FindWidget(TEXT("Plank")));
    const FStructProperty* Padding = FindFProperty<FStructProperty>(UBorder::StaticClass(), TEXT("Padding"));
    TestTrue(TEXT("a Border draws the room its child asks for around itself"), Plank && Padding && *Padding->ContainerPtrToValuePtr<FMargin>(Plank) == FMargin(15, 14, 15, 20));
    const UWidget* Column = Widget->WidgetTree->FindWidget(TEXT("Column"));
    const UCanvasPanelSlot* Place = Column ? Cast<UCanvasPanelSlot>(Column->Slot) : nullptr;
    TestTrue(TEXT("the column hangs at the bottom centre"), Place && Place->GetAnchors().Minimum == FVector2D(0.5, 1.0) && Place->GetPosition() == FVector2D(0.0, -40.0) && Place->GetAutoSize());
    Daily.bStops = true;
    const FString Taken = Daily.Run(TEXT(R"((blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :parentSlot "Root" :tree (obj :type "VerticalBox" :name "Navigation")))"));
    TestTrue(FString::Printf(TEXT("a name every widget holds is told, and a free one (%s)"), *Taken), Taken.Contains(TEXT("every Widget has")) && Taken.Contains(TEXT("Navigation_1")));
    return true;
}

bool FMcpDailySequencesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(sequence.create :name "SEQ_DAILY" :path "/Game/DAILY" :frameRate 30 :durationFrames 60)
(sequence.edit_sequence_bindings :edit "add_actor" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A")
(sequence.edit_sequence_tracks :edit "add_track" :path "/Game/DAILY/SEQ_DAILY" :trackType "transform" :actorName "DAILY_A")
(sequence.edit_sequence_tracks :edit "add_keyframe" :path "/Game/DAILY/SEQ_DAILY" :actorName "DAILY_A" :property "Transform" :keys (list
  (obj :frame 0 :value (obj :location (obj :x 0 :y 0 :z 300000)))
  (obj :frame 60 :value (obj :location (obj :x 500 :y 0 :z 300000)))))
(let whole (sequence.get_properties :info "properties" :path "/Game/DAILY/SEQ_DAILY"))
(let who (sequence.get_properties :info "bindings" :path "/Game/DAILY/SEQ_DAILY"))
(let keys (sequence.get_properties :info "keys" :path "/Game/DAILY/SEQ_DAILY" :trackName "Transform"))
(return (list whole.lengthInFrames (len who.bindings) keys.keyCount))
)"));
    const ULevelSequence* Sequence = Daily.Asset<ULevelSequence>(TEXT("SEQ_"));
    if (Daily.bOff || !TestTrue(TEXT("a level sequence is there"), Sequence && Sequence->GetMovieScene()))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("sixty frames, one actor, two keys on each of three axes"), Read, FString(TEXT("60 1 6")));
    TestEqual(TEXT("at thirty frames a second"), Sequence->GetMovieScene()->GetDisplayRate(), FFrameRate(30, 1));
    return true;
}
#endif
