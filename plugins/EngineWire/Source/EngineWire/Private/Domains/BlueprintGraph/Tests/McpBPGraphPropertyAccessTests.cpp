// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPGraphPropertyAccessTest, "EngineWire.BlueprintGraph.PropertyAccess",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Property Access node takes its type from its Path and compiles once wired, whichever way the Path was written. Written
// as a plain property it left the output without a type, and the compile closed the editor: the path leads through another
// object (the pawn), whose value the compiler keeps in a variable the node asks for as it is made anew. A path that leads
// nowhere is refused on each of those ways, and so is the node outside an Animation Blueprint, where the engine closes the
// editor as well.
bool FMcpBPGraphPropertyAccessTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = TEXT("/Temp/McpPropertyAccess_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const auto Make = [&Folder](const TCHAR* Name, UClass* Parent, UClass* Class, UClass* Generated)
    {
        return FKismetEditorUtilities::CreateBlueprint(Parent, CreatePackage(*(Folder / Name)), Name, BPTYPE_Normal, Class, Generated);
    };
    UAnimBlueprint* Anim = Cast<UAnimBlueprint>(Make(TEXT("ABP_Eyes"), UAnimInstance::StaticClass(), UAnimBlueprint::StaticClass(),
                                                     UAnimBlueprintGeneratedClass::StaticClass()));
    UBlueprint* Actor = Make(TEXT("BP_Eyes"), AActor::StaticClass(), UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestTrue(TEXT("an Animation Blueprint with an event graph and an Actor Blueprint"), Anim && Anim->UbergraphPages.Num() > 0 && Actor))
    {
        return false;
    }
    Anim->bIsTemplate = true; // it compiles without a skeleton
    McpSafeCompileBlueprint(Anim);
    McpSafeCompileBlueprint(Actor);

    const auto Run = [](const TCHAR* Tool, const FString& Json)
    {
        const FString Id = TEXT("property-access-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Payload);
        return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, Tool, Payload, nullptr); }, false);
    };
    const auto Batch = [&Run](const UBlueprint* Into, const FString& Steps)
    {
        return Run(TEXT("manage_blueprint"), FString::Printf(TEXT(R"({"action": "build_graph", "blueprintPath": "%s", "operations": [%s]})"),
                                                             *Into->GetPackage()->GetName(), *Steps));
    };
    const auto Compiled = [](const FMcpCapturedResponse& Reply)
    {
        return Reply.bSuccess && Reply.Result.IsValid() && Reply.Result->GetBoolField(TEXT("compiled"));
    };
    // The newest Property Access node of a graph, looked up each time: a refused batch puts the graph back.
    const auto Newest = [](const UEdGraph* Graph)
    {
        UEdGraphNode* Found = nullptr;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            Found = Node && Node->GetClass()->GetName() == TEXT("K2Node_PropertyAccess") ? Node : Found;
        }
        return Found;
    };
    const auto Access = [Anim, &Newest] { return Newest(Anim->UbergraphPages[0]); };
    const auto PathOf = [](const UEdGraphNode* Node)
    {
        const FArrayProperty* Path = Node ? FindFProperty<FArrayProperty>(Node->GetClass(), TEXT("Path")) : nullptr;
        return Path ? FString::Join(*Path->ContainerPtrToValuePtr<TArray<FString>>(Node), TEXT(".")) : FString();
    };
    // A plain property of an object: the newest node, or the graph it is in.
    const auto Plain = [&Run](const UObject* On, const FString& Property, const TCHAR* Value)
    {
        return Run(TEXT("inspect"), FString::Printf(TEXT(R"({"action": "set_property", "objectPath": "%s", "propertyName": "%s", "value": %s})"),
                                                    *On->GetPathName(), *Property, Value));
    };
    const auto Lost = [](const FMcpCapturedResponse& Reply)
    {
        return !Reply.bSuccess && Reply.Message.Contains(TEXT("TryGetPawnOwner.NoSuchHeight"));
    };
    const auto IsTyped = [](const UEdGraphNode* Node)
    {
        const UEdGraphPin* Value = Node ? Node->FindPin(TEXT("Value"), EGPD_Output) : nullptr;
        return Value && Value->PinType.PinCategory == UEdGraphSchema_K2::PC_Real;
    };
    // An event that keeps what the node Read (a step's id or a guid) gives in the variable Eyes.
    const auto Keep = [](const TCHAR* Event, const FString& Read)
    {
        return FString::Printf(TEXT(R"({"edit": "add_event", "id": "event", "customEventName": "%s"},
            {"edit": "create_node", "id": "keep", "nodeType": "VariableSet", "memberName": "Eyes"},
            {"edit": "connect_pins", "from": "$event.then", "to": "$keep.execute"},
            {"edit": "connect_pins", "fromNodeId": "%s", "fromPinName": "Value", "to": "$keep.Eyes"})"), Event, *Read);
    };

    // The node first, its Path as a plain property, then the wire and the compile.
    const FMcpCapturedResponse Placed = Batch(Anim, TEXT(R"({"edit": "add_variable", "variableName": "Eyes", "variableType": "Double"},
        {"edit": "create_node", "nodeType": "K2Node_PropertyAccess"})"));
    if (TestNotNull(FString::Printf(TEXT("a Property Access node (%s)"), *Placed.Message), Access()))
    {
        const FString Guid = Access()->NodeGuid.ToString();
        const FMcpCapturedResponse Written = Plain(Access(), TEXT("Path"), TEXT(R"(["TryGetPawnOwner", "BaseEyeHeight"])"));
        TestTrue(FString::Printf(TEXT("a Path written as a plain property types its output (%s)"), *Written.Message), Written.bSuccess && IsTyped(Access()));
        const FMcpCapturedResponse Wired = Batch(Anim, Keep(TEXT("Look"), Guid));
        TestTrue(FString::Printf(TEXT("and it compiles once wired (%s)"), *Wired.Message), Compiled(Wired));

        // A wire gives the output a type of its own, which hid a path that leads nowhere.
        const FMcpCapturedResponse Set = Run(TEXT("manage_blueprint"), FString::Printf(
            TEXT(R"({"action": "set_node_property", "blueprintPath": "%s", "nodeId": "%s", "propertyName": "Path", "propertyValue": ["TryGetPawnOwner", "NoSuchHeight"]})"),
            *Anim->GetPackage()->GetName(), *Guid));
        TestTrue(FString::Printf(TEXT("a wired node refuses a path that leads nowhere (%s)"), *Set.Message), Lost(Set));
        const TCHAR* const Typo = TEXT(R"(["TryGetPawnOwner", "NoSuchHeight"])");
        const FMcpCapturedResponse Whole = Plain(Access(), TEXT("Path"), Typo);
        TestTrue(FString::Printf(TEXT("as a plain property too (%s)"), *Whole.Message), Lost(Whole));
        const FMcpCapturedResponse Entry = Plain(Access(), TEXT("Path[1]"), TEXT(R"("NoSuchHeight")"));
        TestTrue(FString::Printf(TEXT("and one entry of it (%s)"), *Entry.Message), Lost(Entry));
        const UEdGraph* const Graph = Anim->UbergraphPages[0];
        const FMcpCapturedResponse Reached = Plain(Graph, FString::Printf(TEXT("Nodes[%d].Path"), Graph->Nodes.Find(Access())), Typo);
        TestTrue(FString::Printf(TEXT("and one reached through its graph (%s)"), *Reached.Message), Lost(Reached));
        TestEqual(TEXT("and keeps its own"), PathOf(Access()), FString(TEXT("TryGetPawnOwner.BaseEyeHeight")));

        Access()->NodeComment = TEXT("Eyes");
        const FMcpCapturedResponse Listed = Batch(Anim, FString::Printf(
            TEXT(R"({"edit": "set_node_property", "nodeId": "%s", "propertyName": "NodeComment", "propertyValue": ["a"]})"), *Guid));
        TestTrue(FString::Printf(TEXT("a list for a text is refused, the text kept (%s)"), *Listed.Message),
                 !Listed.bSuccess && Access() && Access()->NodeComment == TEXT("Eyes"));
    }

    const FMcpCapturedResponse Made = Batch(Anim, TEXT(R"({"edit": "create_node", "id": "read", "nodeType": "K2Node_PropertyAccess",
        "properties": {"Path": ["TryGetPawnOwner", "BaseEyeHeight"]}}, )") + Keep(TEXT("LookAgain"), TEXT("$read")));
    TestTrue(FString::Printf(TEXT("made with its Path, wired and compiled in one batch (%s)"), *Made.Message), Compiled(Made) && IsTyped(Access()));

    const int32 Count = Anim->UbergraphPages[0]->Nodes.Num();
    const FMcpCapturedResponse Nowhere = Batch(Anim, TEXT(R"({"edit": "create_node", "nodeType": "K2Node_PropertyAccess",
        "properties": {"Path": ["TryGetPawnOwner", "NoSuchHeight"]}})"));
    TestTrue(FString::Printf(TEXT("a path that leads nowhere is refused by name (%s)"), *Nowhere.Message), Lost(Nowhere));
    TestEqual(TEXT("and leaves no node"), Anim->UbergraphPages[0]->Nodes.Num(), Count);

    // The anim graph's own setter reaches such a node in the AnimGraph.
    Batch(Anim, TEXT(R"({"edit": "create_node", "graphName": "AnimGraph", "nodeType": "K2Node_PropertyAccess"})"));
    const UEdGraph* Pose = nullptr;
    for (const UEdGraph* Graph : Anim->FunctionGraphs)
    {
        Pose = Graph && Graph->GetName() == TEXT("AnimGraph") ? Graph : Pose;
    }
    if (TestTrue(TEXT("a Property Access node in the AnimGraph"), Pose && Newest(Pose)))
    {
        const auto SetValue = [&](const TCHAR* Last)
        {
            return Run(TEXT("animation_physics"), FString::Printf(TEXT(R"({"subAction": "set_anim_graph_node_value", "blueprintPath": "%s", "nodeId": "%s",
                "propertyName": "Path", "value": ["TryGetPawnOwner", "%s"], "save": false})"), *Anim->GetPathName(), *Newest(Pose)->NodeGuid.ToString(), Last));
        };
        const FMcpCapturedResponse Typo = SetValue(TEXT("NoSuchHeight"));
        TestTrue(FString::Printf(TEXT("a path that leads nowhere is refused there (%s)"), *Typo.Message), Lost(Typo));
        const FMcpCapturedResponse Right = SetValue(TEXT("BaseEyeHeight"));
        TestTrue(FString::Printf(TEXT("and one that leads somewhere types its output (%s)"), *Right.Message), Right.bSuccess && IsTyped(Newest(Pose)));
    }

    const FMcpCapturedResponse Elsewhere = Batch(Actor, TEXT(R"({"edit": "create_node", "nodeType": "K2Node_PropertyAccess"})"));
    TestEqual(FString::Printf(TEXT("the node is refused in an Actor Blueprint (%s)"), *Elsewhere.Message), Elsewhere.ErrorCode, FString(TEXT("NODE_NOT_ALLOWED_IN_GRAPH")));
    // One that is there already, as an earlier version left it, is refused as it is wired.
    if (TestTrue(TEXT("a Property Access node to copy"), Access() && Actor->UbergraphPages.Num() > 0))
    {
        UEdGraphNode* Stray = NewObject<UEdGraphNode>(Actor->UbergraphPages[0], Access()->GetClass(), NAME_None, RF_Transactional);
        Actor->UbergraphPages[0]->AddNode(Stray, false, false);
        Stray->CreateNewGuid();
        Stray->AllocateDefaultPins();
        const FMcpCapturedResponse Wired = Batch(Actor, TEXT(R"({"edit": "add_variable", "variableName": "Eyes", "variableType": "Double"}, )") +
                                                            Keep(TEXT("Look"), Stray->NodeGuid.ToString()));
        TestEqual(FString::Printf(TEXT("and so is a wire from one left there (%s)"), *Wired.Message), Wired.ErrorCode, FString(TEXT("NODE_NOT_ALLOWED_IN_GRAPH")));
    }

    for (UBlueprint* Blueprint : {static_cast<UBlueprint*>(Anim), Actor})
    {
        McpLetGoBlueprint(Blueprint);
        Blueprint->GetPackage()->MarkAsGarbage();
    }
    return true;
}
#endif
