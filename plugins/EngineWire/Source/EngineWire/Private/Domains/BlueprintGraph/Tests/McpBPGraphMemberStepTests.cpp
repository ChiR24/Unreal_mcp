// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_InputKey.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPGraphMemberStepTest, "EngineWire.BlueprintGraph.MemberStep",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a batch's steps declare is there afterwards, or the step says why not: an event's parameters sent under
// add_function's word for them were dropped, a function lost its input of another Blueprint's class, and a key node made
// with its key listened to none.
bool FMcpBPGraphMemberStepTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = TEXT("/Temp/McpMemberStep_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const auto Make = [&Folder](const TCHAR* Name)
    {
        UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), CreatePackage(*(Folder / Name)), Name, BPTYPE_Normal,
                                                                       UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
        McpSafeCompileBlueprint(Blueprint);
        return Blueprint;
    };
    UBlueprint* Tile = Make(TEXT("BP_Tile"));
    UBlueprint* Board = Make(TEXT("BP_Board"));
    const auto Run = [&Folder](const TCHAR* Action, const FString& Fields)
    {
        const FString Id = TEXT("member-step-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
            TEXT(R"({"action": "%s", "blueprintPath": "%s/BP_Board", %s})"), Action, *Folder, *Fields)), Payload);
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
        }, false);
    };
    const auto Batch = [&Run](const FString& Steps) { return Run(TEXT("build_graph"), FString::Printf(TEXT(R"("operations": [%s])"), *Steps)); };
    const auto InputsOf = [Board](const TCHAR* Function)
    {
        TArray<FString> Names;
        for (const UEdGraph* Graph : Board->FunctionGraphs)
        {
            const UK2Node_FunctionEntry* Entry = Graph && Graph->GetName() == Function ? McpBlueprintUtils::FirstNodeOfClass<UK2Node_FunctionEntry>(Graph) : nullptr;
            for (const TSharedPtr<FUserPinInfo>& Pin : Entry ? Entry->UserDefinedPins : TArray<TSharedPtr<FUserPinInfo>>())
            {
                Names.Add(Pin->PinName.ToString() + (Entry->FindPin(Pin->PinName) ? TEXT("") : TEXT(" (no pin)")));
            }
        }
        return FString::Join(Names, TEXT(", "));
    };

    const FMcpCapturedResponse Made = Batch(FString::Printf(TEXT(R"({"edit": "add_function", "functionName": "TileHit", "inputs": [{"name": "Tile", "type": "%s/BP_Tile.BP_Tile_C"}, {"name": "Points", "type": "int"}]})"), *Folder));
    TestTrue(FString::Printf(TEXT("a function that takes another Blueprint is made (%s)"), *Made.Message), Made.bSuccess);
    TestEqual(TEXT("with that input"), InputsOf(TEXT("TileHit")), FString(TEXT("Tile, Points")));
    McpSafeCompileBlueprint(Tile);
    TestEqual(TEXT("which it keeps when the other Blueprint compiles"), InputsOf(TEXT("TileHit")), FString(TEXT("Tile, Points")));

    const FMcpCapturedResponse Refused = Batch(TEXT(R"({"edit": "add_event", "customEventName": "Answer", "inputs": [{"name": "Number", "type": "int"}]})"));
    TestFalse(TEXT("an event's parameters under a function's word are refused"), Refused.bSuccess);
    TestTrue(FString::Printf(TEXT("with the word it reads (%s)"), *Refused.Message),
             Refused.Message.Contains(TEXT("does not read inputs")) && Refused.Message.Contains(TEXT("parameters")));
    const FMcpCapturedResponse Named = Batch(TEXT(R"({"edit": "add_event", "eventType": "CustomEvent", "customEventName": "Answered", "parameters": [{"name": "Number", "type": "int"}]})"));
    TestTrue(FString::Printf(TEXT("a custom event is made under the node's name for it too (%s)"), *Named.Message), Named.bSuccess);

    const FMcpCapturedResponse Key = Batch(TEXT(R"({"edit": "create_node", "nodeType": "K2Node_InputKey", "properties": {"InputKey": "F"}})"));
    TestTrue(FString::Printf(TEXT("a key node is made (%s)"), *Key.Message), Key.bSuccess);
    const UK2Node_InputKey* Node = Board->UbergraphPages.Num() > 0 ? McpBlueprintUtils::FirstNodeOfClass<UK2Node_InputKey>(Board->UbergraphPages[0]) : nullptr;
    TestTrue(TEXT("listening to the key it was given"), Node && Node->InputKey == EKeys::F);
    const FMcpCapturedResponse Unknown = Batch(TEXT(R"({"edit": "create_node", "nodeType": "K2Node_InputKey", "properties": {"Colour": "red"}})"));
    TestTrue(FString::Printf(TEXT("a property it has not is refused by name (%s)"), *Unknown.Message), !Unknown.bSuccess && Unknown.Message.Contains(TEXT("Colour")));

    // The id read_graph_as_code prints names a node to every graph call, but remove_event took a whole GUID only.
    Batch(TEXT(R"({"edit": "add_event", "customEventName": "Gone"})"));
    const auto Event = [Board] { return Board->UbergraphPages.Num() > 0 ? McpBlueprintUtils::FirstNodeOfClass<UK2Node_CustomEvent>(Board->UbergraphPages[0]) : nullptr; };
    if (TestNotNull(TEXT("an event is made"), Event()))
    {
        const FMcpCapturedResponse Removed = Run(TEXT("remove_event"), FString::Printf(TEXT(R"("nodeId": "n%s")"), *Event()->NodeGuid.ToString().Left(6).ToLower()));
        TestTrue(FString::Printf(TEXT("and removed by its short id (%s)"), *Removed.Message), Removed.bSuccess && !Event());
    }

    for (UBlueprint* Blueprint : {Board, Tile})
    {
        Blueprint->ClearFlags(RF_Public | RF_Standalone);
        Blueprint->MarkAsGarbage();
        Blueprint->GetPackage()->MarkAsGarbage();
    }
    return true;
}
#endif
