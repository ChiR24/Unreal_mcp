// McpDailyKeptTests.cpp — calls that say they kept something, held to it (McpDailyCalls.h): the row a list is drawn with,
// Blueprints refreshed together of which one no longer compiles, and what a parent does in an event its child has too.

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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyParentsTest, "EngineWire.Daily.Parents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A new child comes with greyed-out nodes for its parent's Tick, which are nobody's work. Its own Tick then runs in place of the
// parent's: told once, with the statement that runs both, which no node menu offers and code can write.
bool FMcpDailyParentsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Alone = Daily.Run(TEXT(R"ew(
(let lead (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath lead.blueprintPath :variableName "Beat" :variableType "Float" :defaultValue 0)
(blueprint.write_graph_from_code :blueprintPath lead.blueprintPath :code "(event EventTick (DeltaSeconds)\n  (Variables|Default|SetBeat (+ (Variables|Default|GetBeat) DeltaSeconds)))")
(let walk (blueprint.create :name "ROW_DAILY" :savePath "/Game/DAILY" :parentClass lead.blueprintPath))
(let own (blueprint.write_graph_from_code :blueprintPath walk.blueprintPath :code "(event EventTick (DeltaSeconds)\n  (Development|PrintString \"step\"))"))
(return (list own.compilerStatus (contains own.code "Parent:")))
)ew"));
    if (Daily.bOff)
    {
        return true;
    }
    TestEqual(TEXT("written, and the parent's is not called"), Alone, FString(TEXT("UpToDate 0")));
    const auto Told = [&Daily] { return FString::Join(Daily.Warnings, TEXT(" ")); };
    TestTrue(TEXT("which is said: ") + Told(), Told().Contains(FString::Printf(TEXT("(|Parent:Tick DeltaSeconds) runs BP_%s's"), *Daily.Name)));
    TestEqual(TEXT("the call is one new node, and stays in the next change"), Daily.Run(TEXT(R"ew(
(let both (blueprint.write_graph_from_code :blueprintPath "/Game/DAILY/ROW_DAILY" :graphName "EventGraph" :edits (list (obj :find "(Development|PrintString" :replaceWith "(|Parent:Tick DeltaSeconds)\n  (Development|PrintString"))))
(let next (blueprint.write_graph_from_code :blueprintPath "/Game/DAILY/ROW_DAILY" :graphName "EventGraph" :edits (list (obj :find "\"step\"" :replaceWith "\"on\""))))
(return (list both.compilerStatus both.created (contains both.code "(|Parent:Tick DeltaSeconds)") next.compilerStatus next.created (contains next.code "(|Parent:Tick DeltaSeconds)")))
)ew")), FString(TEXT("UpToDate 1 1 UpToDate 0 1")));
    TestFalse(TEXT("and nothing is lost any more: ") + Told(), Told().Contains(TEXT("no longer runs")));
    TestEqual(TEXT("the lines of its code with a word in them, and by a neighbouring name of the parameter"), Daily.Run(TEXT(R"ew(
(let found (blueprint.read_graph_as_code :blueprintPath "/Game/DAILY/ROW_DAILY" :words (list "parent:tick" "nothing of the kind")))
(let print (blueprint.read_graph_as_code :blueprintPath "/Game/DAILY/ROW_DAILY" :graphName "EventGraph" :search "printstring"))
(let line (nth found.lines 0))
(return (list found.lineCount line.graph line.entry (contains line.text "(|Parent:Tick DeltaSeconds)") print.lineCount (try found.code "no code")))
)ew")), FString(TEXT("1 EventGraph EventTick 1 1 no code")));
    return true;
}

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
