// McpDailyKeptTests.cpp — calls that say they kept something, held to it (McpDailyCalls.h): the row a list is drawn with, and
// Blueprints refreshed together of which one no longer compiles.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/IUserListEntry.h"
#include "Blueprint/IUserObjectListEntry.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "WidgetBlueprint.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyListRowsTest, "EngineWire.Daily.ListRows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyRefreshedTest, "EngineWire.Daily.Refreshed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyListRowsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"(
(blueprint.edit_widget_blueprint :edit "create" :widgetPath "/Game/DAILY/ROW_DAILY")
(blueprint.edit_widget_blueprint :edit "create" :widgetPath "/Game/DAILY/WBP_DAILY")
(blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :tree (obj :type "CanvasPanel" :name "Root"))
)"));
    UWidgetBlueprint* Row = Daily.Asset<UWidgetBlueprint>(TEXT("ROW_"));
    if (Daily.bOff || !TestNotNull(TEXT("the row is there"), Row))
    {
        return Daily.bOff;
    }
    // Only the interface below it, which a list view does not fill, with an event of its own: it was taken for the whole.
    FBlueprintEditorUtils::ImplementNewInterface(Row, MCP_CLASS_ID(UUserListEntry::StaticClass()));
    FKismetEditorUtilities::CompileBlueprint(Row);
    const FName Selected = TEXT("BP_OnItemSelectionChanged");
    int32 PosY = 0;
    UK2Node_Event* Event = FKismetEditorUtilities::AddDefaultEventNode(Row, FBlueprintEditorUtils::FindEventGraph(Row), Selected, UUserListEntry::StaticClass(), PosY);
    if (!TestNotNull(TEXT("the row's own event is there"), Event)) return false;
    Event->SetEnabledState(ENodeEnabledState::Enabled);
    const FString Read = Daily.Run(TEXT(R"(
(let one (blueprint.add_list_view :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Rows" :parentSlot "Root" :entryWidgetClass "/Game/DAILY/ROW_DAILY"))
(let two (blueprint.add_list_view :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "More" :parentSlot "Root" :entryWidgetClass "/Game/DAILY/ROW_DAILY"))
(return (list one.entryInterfaceAdded one.entryBlueprintSaved two.entryInterfaceAdded))
)"));
    TestEqual(TEXT("the row is given what a list fills, once, and saved with it"), Read, FString(TEXT("1 1 0")));
    TestTrue(TEXT("a list can fill it"), Row->GeneratedClass->ImplementsInterface(UUserObjectListEntry::StaticClass()));
    TestTrue(TEXT("it compiles, its own event with it"), Row->Status != BS_Error && Row->ImplementedInterfaces.Num() == 1
        && FBlueprintEditorUtils::FindOverrideForFunction(Row, UUserListEntry::StaticClass(), Selected) == Event
        && Row->GeneratedClass->FindFunctionByName(Selected, EIncludeSuperFlag::ExcludeSuper));
    TestEqual(TEXT("one it has by a wider one is there already"), Daily.Run(TEXT(R"(
(let has (blueprint.implement_interface :blueprintPath "/Game/DAILY/ROW_DAILY" :interfacePath "/Script/UMG.UserListEntry"))
(return (list has.changed))
)")), FString(TEXT("0")));
    const UWidgetBlueprint* List = Daily.Asset<UWidgetBlueprint>(TEXT("WBP_"));
    TestTrue(TEXT("the widget that holds the lists compiles"), List && List->Status != BS_Error);
    Daily.bStops = true;
    const FString Said = Daily.Run(TEXT(R"((blueprint.add_list_view :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Third" :parentSlot "Root" :entryWidgetClass "/Script/UMG.UserWidget"))"));
    TestTrue(TEXT("a native class without it is refused: ") + Said, Said.Contains(TEXT("does not implement User Object List Entry")));
    return true;
}

bool FMcpDailyRefreshedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const TCHAR* Refresh = TEXT(R"((let done (asset.maintain_content :maintenance "refresh_blueprints" :folderPath "/Game/DAILY"))
(return (list done.details.refreshedCount done.details.savedCount (len done.details.compileErrors))))");
    Daily.Run(TEXT(R"ew(
(blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor")
(let bad (blueprint.create :name "BB_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath bad.blueprintPath :variableName "Charge" :variableType "Integer" :defaultValue 1)
(blueprint.write_graph_from_code :blueprintPath bad.blueprintPath :code "(event EventBeginPlay (Variables|Default|SetCharge 5))")
)ew"));
    UBlueprint* Bad = Daily.Asset<UBlueprint>(TEXT("BB_"));
    if (Daily.bOff || !TestNotNull(TEXT("two Blueprints are there"), Bad))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("both are refreshed and saved, and none is broken"), Daily.Run(Refresh, {TEXT("asset.maintain_content")}), FString(TEXT("2 2 0")));
    Bad->NewVariables.Reset(); // the node that sets it sets nothing now, as after its class lost it
    Daily.bStops = true;
    const FString Said = Daily.Run(Refresh, {TEXT("asset.maintain_content")});
    TestTrue(FString::Printf(TEXT("one that does not compile is no success, and is told (%s): %s"), *Daily.ErrorCode, *Said),
             Daily.ErrorCode == TEXT("COMPILE_FAILED") && Said.Contains(TEXT("1 do not compile")));
    return true;
}
#endif
