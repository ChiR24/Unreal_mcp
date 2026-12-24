// McpBPGraphBatchHoldTests.cpp — variables, functions and components added one after the other in one call are compiled once,
// and are what was asked for all the same: each default on the class, a wrong one refused under its own step's number, and
// nothing left uncompiled when the last of them was there already.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Components/PointLightComponent.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPGraphBatchHoldTest, "EngineWire.BlueprintGraph.BatchCompilesOnce",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBPGraphBatchHoldTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Path = TEXT("/Temp/McpBatchHold_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/BP_Hold");
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), CreatePackage(*Path), TEXT("BP_Hold"), BPTYPE_Normal,
                                                                   UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    McpSafeCompileBlueprint(Blueprint);
    int32 Compiles = 0;
    Blueprint->OnCompiled().AddLambda([&Compiles](UBlueprint*) { ++Compiles; });
    const auto Run = [&](const TCHAR* Action, const FString& Operations)
    {
        const FString Id = TEXT("batch-hold-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
            TEXT(R"({"action": "%s", "blueprintPath": "%s", "operations": [%s]})"), Action, *Path, *Operations)), Payload);
        Compiles = 0;
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
        }, false);
    };
    const auto DefaultOf = [Blueprint](const TCHAR* Name)
    {
        const FProperty* Property = Blueprint->GeneratedClass->FindPropertyByName(Name);
        FString Text;
        if (Property) MCP_PROPERTY_EXPORT_TEXT(Property, Text, Property->ContainerPtrToValuePtr<void>(Blueprint->GeneratedClass->GetDefaultObject()), nullptr, nullptr, PPF_None);
        return Property ? Text : FString(TEXT("not on the class"));
    };

    const FMcpCapturedResponse Made = Run(TEXT("build_graph"), TEXT(R"({"edit": "add_variable", "variableName": "Lives", "variableType": "int", "defaultValue": 5},
        {"edit": "add_variable", "variableName": "Title", "variableType": "string", "defaultValue": "Go"},
        {"edit": "add_function", "functionName": "Refill"},
        {"edit": "add_variable", "variableName": "Home", "variableType": "Vector", "defaultValue": {"x": 1, "y": 2, "z": 3}},
        {"edit": "add_variable", "variableName": "bReady", "variableType": "bool"},
        {"edit": "create_node", "nodeType": "VariableGet", "variableName": "Lives"})"));
    TestTrue(FString::Printf(TEXT("a batch of five additions and a node runs (%s)"), *Made.Message), Made.bSuccess);
    TestTrue(FString::Printf(TEXT("compiled once for the five and once at its end (%d)"), Compiles), Compiles <= 2);
    TestEqual(TEXT("a number's default is on the class"), DefaultOf(TEXT("Lives")), FString(TEXT("5")));
    TestEqual(TEXT("a text's"), DefaultOf(TEXT("Title")), FString(TEXT("Go")));
    TestTrue(FString::Printf(TEXT("a vector's (%s)"), *DefaultOf(TEXT("Home"))), DefaultOf(TEXT("Home")).Contains(TEXT("Y=2")));
    TestTrue(TEXT("the last one, and the function"), DefaultOf(TEXT("bReady")) == TEXT("False") && Blueprint->GeneratedClass->FindFunctionByName(TEXT("Refill")));

    const FMcpCapturedResponse Wrong = Run(TEXT("build_graph"), TEXT(R"({"edit": "add_variable", "variableName": "Speed", "variableType": "float", "defaultValue": 2},
        {"edit": "add_variable", "variableName": "Count", "variableType": "int", "defaultValue": "many"},
        {"edit": "add_variable", "variableName": "Late", "variableType": "bool"})"));
    TestTrue(FString::Printf(TEXT("a default that does not fit is refused under its own number (%s)"), *Wrong.Message),
             !Wrong.bSuccess && Wrong.ErrorCode == TEXT("DEFAULT_NOT_APPLIED") && Wrong.Message.Contains(TEXT("operations[1]")) && Wrong.Message.Contains(TEXT("Count")));
    TestTrue(TEXT("and nothing of that batch stays"), FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, TEXT("Speed")) == INDEX_NONE &&
             FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, TEXT("Late")) == INDEX_NONE);

    const FMcpCapturedResponse There = Run(TEXT("build_graph"), TEXT(R"({"edit": "add_variable", "variableName": "Lives", "variableType": "int", "defaultValue": 9},
        {"edit": "add_variable", "variableName": "Fuel", "variableType": "float", "defaultValue": 0.5},
        {"edit": "add_variable", "variableName": "Title", "variableType": "string"},
        {"edit": "create_node", "nodeType": "VariableGet", "variableName": "Fuel"})"));
    TestTrue(FString::Printf(TEXT("one that is there already changes nothing for the others (%s)"), *There.Message), There.bSuccess);
    TestTrue(FString::Printf(TEXT("the new one has its default (%s)"), *DefaultOf(TEXT("Fuel"))), DefaultOf(TEXT("Fuel")).StartsWith(TEXT("0.5")));
    TestEqual(TEXT("the old one keeps its own"), DefaultOf(TEXT("Lives")), FString(TEXT("5")));

    const FMcpCapturedResponse Parts = Run(TEXT("modify_scs"), TEXT(R"({"type": "add_component", "componentName": "Base", "componentClass": "SceneComponent"},
        {"type": "add_component", "componentName": "Lamp", "componentClass": "PointLightComponent", "attachTo": "Base", "properties": {"Intensity": 123}},
        {"type": "add_component", "componentName": "Base", "componentClass": "SceneComponent"},
        {"type": "modify_component", "componentName": "Lamp", "properties": {"AttenuationRadius": 321}})"));
    TestTrue(FString::Printf(TEXT("components are added in one call (%s)"), *Parts.Message), Parts.bSuccess);
    TestTrue(FString::Printf(TEXT("compiled once for them and once at its end (%d)"), Compiles), Compiles <= 2);
    const USCS_Node* Base = Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Base"));
    const USCS_Node* Lamp = Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Lamp"));
    const UPointLightComponent* Light = Lamp ? Cast<UPointLightComponent>(Lamp->ComponentTemplate) : nullptr;
    TestTrue(TEXT("each under its parent, with what it was given"), Base && Light && Base->ChildNodes.Contains(Lamp) && Light->Intensity == 123.0f && Light->AttenuationRadius == 321.0f);
    TestTrue(TEXT("and on the class"), Blueprint->GeneratedClass->FindPropertyByName(TEXT("Base")) && Blueprint->GeneratedClass->FindPropertyByName(TEXT("Lamp")));

    // A mesh put on a hidden part is told of, but not to one who hides it in the same step.
    const auto ToldHidden = [](const FMcpCapturedResponse& Reply)
    {
        const TArray<TSharedPtr<FJsonValue>>* Said = nullptr;
        return Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("warnings"), Said) &&
               Said->ContainsByPredicate([](const TSharedPtr<FJsonValue>& Each) { return Each->AsString().Contains(TEXT("is hidden")); });
    };
    TestFalse(TEXT("one who hides a part with its mesh is not told"), ToldHidden(Run(TEXT("modify_scs"), TEXT(R"({"type": "add_component", "componentName": "Box", "componentClass": "StaticMeshComponent"},
        {"type": "modify_component", "componentName": "Box", "meshPath": "/Engine/BasicShapes/Cube.Cube", "properties": {"bVisible": false}})"))));
    TestTrue(TEXT("a mesh for a part hidden before is"), ToldHidden(Run(TEXT("modify_scs"), TEXT(R"({"type": "modify_component", "componentName": "Box", "meshPath": "/Engine/BasicShapes/Sphere.Sphere"})"))));

    McpLetGoBlueprint(Blueprint);
    Blueprint->GetPackage()->MarkAsGarbage();
    return true;
}
#endif
