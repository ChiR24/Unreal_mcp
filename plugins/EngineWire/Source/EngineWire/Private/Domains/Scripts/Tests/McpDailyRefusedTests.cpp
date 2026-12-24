// McpDailyRefusedTests.cpp — a widget's property and a node's setting, sent as text or as an object: a struct's text keeps the
// fields it does not name, a value that is refused leaves nothing of itself, and a word that is no boolean is refused.

#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "K2Node_InputKey.h"
#include "WidgetBlueprint.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyRefusedTest, "EngineWire.Daily.Refused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyRefusedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    AddExpectedError(TEXT("OutlineSettings"), EAutomationExpectedErrorFlags::Contains, 0); // the engine's converter logs what it refuses
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(blueprint.edit_widget_blueprint :edit "create" :widgetPath "/Game/DAILY/WBP_DAILY")
(blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :tree (obj :type "CanvasPanel" :name "Root" :children (list (obj :type "TextBlock" :name "Word" :text "READY" :fontSize 46))))
(blueprint.set_widget_layout :layoutProperty "style" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :propertyName "Font" :value "(Size=24)")
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(let key (blueprint.edit_graph :edit "batch" :blueprintPath made.blueprintPath :operations (list (obj :edit "create_node" :nodeType "K2Node_InputKey" :properties (obj :InputKey "F")))))
(return (list "made"))
)ew"));
    const UWidgetBlueprint* Widget = Daily.Asset<UWidgetBlueprint>(TEXT("WBP_"));
    const UBlueprint* Board = Daily.Asset<UBlueprint>(TEXT("BP_"));
    const UTextBlock* Word = Widget && Widget->WidgetTree ? Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("Word"))) : nullptr;
    const UK2Node_InputKey* Key = Board && Board->UbergraphPages.Num() > 0 ? McpBlueprintUtils::FirstNodeOfClass<UK2Node_InputKey>(Board->UbergraphPages[0]) : nullptr;
    if (Daily.bOff || !TestTrue(TEXT("a text block and a key node are there"), Word && Key))
    {
        return Daily.bOff;
    }
    const UObject* const Face = McpTextBlockFont(Word).FontObject;
    TestTrue(TEXT("a text that names the font's size keeps its face"), Face && McpTextBlockFont(Word).Size == 24);

    Daily.bStops = true;
    Daily.Run(TEXT(R"ew((blueprint.set_widget_layout :layoutProperty "style" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :propertyName "Font" :value (obj :FontObject "/Engine/EngineFonts/RobotoDistanceField.RobotoDistanceField" :OutlineSettings 5)))ew"));
    TestEqual(TEXT("a font with a field it cannot take is refused"), Daily.ErrorCode, FString(TEXT("SET_PROPERTY_FAILED")));
    TestTrue(TEXT("and nothing of it is written"), McpTextBlockFont(Word).FontObject == Face && McpTextBlockFont(Word).Size == 24);
    const auto Consume = [&Daily, Key](const TCHAR* Value)
    {
        Daily.Run(*FString::Printf(TEXT(R"ew((blueprint.edit_graph :edit "set_node_property" :blueprintPath "/Game/DAILY/BP_DAILY" :nodeId "%s" :propertyName "bConsumeInput" :propertyValue "%s"))ew"),
                                   *Key->NodeGuid.ToString(), Value));
        return Key->bConsumeInput != 0;
    };
    TestTrue(TEXT("a word that is no boolean leaves the setting on"), Consume(TEXT("perhaps")));
    TestEqual(TEXT("and is refused with the reason"), Daily.ErrorCode, FString(TEXT("PROPERTY_SET_FAILED")));
    Daily.bStops = false;
    TestFalse(TEXT("no turns it off"), Consume(TEXT("no")));
    return true;
}
#endif
