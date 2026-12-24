// McpDailyUndoTests.cpp — every daily edit (McpDailyCallsTests.cpp) is one step for Undo: taken back once, the actors, the
// Blueprint, the material and the widget are what they were before the call. What a call leaves out of its step stays behind
// under the user's Ctrl+Z, and a second step takes back somebody else's work.

#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor/TransBuffer.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMeshActor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "WidgetBlueprint.h"

namespace
{
struct FEdit
{
    const TCHAR* What;
    const TCHAR* Script;
    bool bAsks = false; // the step asks for consent
};

int32 UndoSteps()
{
    return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
}

// Runs each edit alone and takes it back once; State tells all that must be as before.
void UndoEach(FMcpDaily& Daily, TConstArrayView<FEdit> Edits, TFunctionRef<FString()> State)
{
    for (const FEdit& Edit : Edits)
    {
        const FString Before = State();
        const int32 Steps = UndoSteps();
        FString Capability = Edit.Script;
        Capability.RemoveFromStart(TEXT("("));
        Capability.LeftInline(Capability.Find(TEXT(" ")));
        Daily.Run(Edit.Script, Edit.bAsks ? TArray<FString>{Capability} : TArray<FString>());
        if (Daily.bOff)
        {
            return;
        }
        Daily.Test.TestNotEqual(FString::Printf(TEXT("%s: done"), Edit.What), State(), Before);
        Daily.Test.TestEqual(FString::Printf(TEXT("%s: one step"), Edit.What), UndoSteps(), Steps + 1);
        GEditor->UndoTransaction();
        Daily.Test.TestEqual(FString::Printf(TEXT("%s: undone"), Edit.What), State(), Before);
    }
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoActorsTest, "EngineWire.Daily.Undone.Actors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoBlueprintsTest, "EngineWire.Daily.Undone.Blueprints", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyUndoLooksTest, "EngineWire.Daily.Undone.Looks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyUndoActorsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000))
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_B" :location (list 900 0 300000))
)"));
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    const auto State = [&Daily]
    {
        FString Said;
        for (const TCHAR* End : {TEXT("_A"), TEXT("_B"), TEXT("_P"), TEXT("_Q")})
        {
            const AActor* Actor = Daily.Actor<AActor>(End);
            const UStaticMeshComponent* Mesh = Actor ? Actor->FindComponentByClass<UStaticMeshComponent>() : nullptr;
            Said += FString(End) + TEXT(": ");
            if (!Actor || !Mesh)
            {
                Said += Actor ? TEXT("no mesh; ") : TEXT("none; ");
                continue;
            }
            const AActor* Parent = Actor->GetAttachParentActor();
            Said += FString::Printf(TEXT("%s, folder %s, %d tags, on %s, lives %g, hidden %d, shadow %d, %s, material %s, %d components; "), *Actor->GetActorTransform().ToHumanReadableString(),
                *Actor->GetFolderPath().ToString(), Actor->Tags.Num(), Parent ? *Parent->GetActorLabel().Right(2) : TEXT("nothing"), Actor->InitialLifeSpan, Actor->IsHidden() || Actor->IsTemporarilyHiddenInEditor(),
                Mesh->CastShadow, *Mesh->GetCollisionProfileName().ToString(), *GetNameSafe(Mesh->GetMaterial(0)), Actor->GetComponents().Num());
        }
        return Said;
    };
    UndoEach(Daily, {
        {TEXT("moved"), TEXT(R"((control_actor.set_transform :transformMode "location" :actorName "DAILY_A" :location (list 100 50 300000)))")},
        {TEXT("two turned"), TEXT(R"((control_actor.set_transform :transformMode "rotation" :actorNames (list "DAILY_A" "DAILY_B") :rotation (list 0 90 0)))")},
        {TEXT("a property"), TEXT(R"((inspect.set_property :actorName "DAILY_A" :propertyName "InitialLifeSpan" :value 7))")},
        {TEXT("a component's property"), TEXT(R"((inspect.set_property :actorName "DAILY_A" :propertyName "StaticMeshComponent.CastShadow" :value false))")},
        {TEXT("two filed"), TEXT(R"((control_actor.set_folder :actorNames (list "DAILY_A" "DAILY_B") :folder "DAILY"))")},
        {TEXT("two values"), TEXT(R"((inspect.set_property :actorName "DAILY_A" :properties (obj :InitialLifeSpan 7 :bHidden true)))")},
        {TEXT("two values on two"), TEXT(R"((inspect.set_property :objectPaths (list "DAILY_A" "DAILY_B") :properties (obj :InitialLifeSpan 7 :bHidden true)))")},
        {TEXT("tagged"), TEXT(R"((control_actor.add_tag :actorName "DAILY_A" :tag "Loud"))")},
        {TEXT("hidden"), TEXT(R"((control_actor.set_visibility :actorName "DAILY_A" :visible false))")},
        {TEXT("another material"), TEXT(R"((control_actor.set_material :actorName "DAILY_A" :materialPath "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"))")},
        {TEXT("another collision"), TEXT(R"((control_actor.set_actor_collision :actorName "DAILY_A" :profile "OverlapAll"))")},
        {TEXT("a light on it"), TEXT(R"((control_actor.edit_component :edit "add" :actorName "DAILY_A" :componentType "PointLightComponent" :componentName "Glow"))")},
        {TEXT("one on the other"), TEXT(R"((control_actor.attach :childActor "DAILY_B" :parentActor "DAILY_A"))")},
        {TEXT("copied"), TEXT(R"((control_actor.duplicate :actorName "DAILY_A" :newName "DAILY_P" :offset (list 0 500 0)))")},
        {TEXT("two placed"), TEXT(R"((control_actor.spawn :spawnKind "batch" :actors (list (obj :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_P" :location (list 0 0 330000)) (obj :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_Q" :location (list 900 0 330000)))))")},
        {TEXT("two deleted"), TEXT(R"((control_actor.delete :actorNames (list "DAILY_A" "DAILY_B")))"), true},
    }, State);
    return true;
}

bool FMcpDailyUndoBlueprintsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FMcpDaily Daily(*this);
    const FString Nodes = Daily.Run(TEXT(R"(
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "Charge" :variableType "Float")
(blueprint.edit_scs :edit "modify" :blueprintPath made.blueprintPath :compile true :applyAndSave true :operations (list
  (obj :type "add_component" :componentName "Lamp" :componentClass "PointLightComponent" :properties (obj :Intensity 123))))
(let one (blueprint.edit_graph :edit "create_node" :blueprintPath made.blueprintPath :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString"))
(let two (blueprint.edit_graph :edit "create_node" :blueprintPath made.blueprintPath :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString" :posX 600))
(return (list one.nodeId two.nodeId))
)"));
    UBlueprint* Blueprint = Daily.Asset<UBlueprint>(TEXT("BP_"));
    FString One, Two;
    if (Daily.bOff || !TestTrue(TEXT("a Blueprint with two nodes"), Blueprint && Nodes.Split(TEXT(" "), &One, &Two)))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    const auto State = [Blueprint]
    {
        FString Said;
        for (const FBPVariableDescription& Variable : Blueprint->NewVariables)
        {
            const FProperty* Property = Blueprint->GeneratedClass->FindPropertyByName(Variable.VarName);
            FString Value;
            if (Property)
            {
                MCP_PROPERTY_EXPORT_TEXT(Property, Value, Property->ContainerPtrToValuePtr<void>(Blueprint->GeneratedClass->GetDefaultObject()), nullptr, nullptr, PPF_None);
            }
            Said += FString::Printf(TEXT("%s %s = %s; "), *Variable.VarName.ToString(), *Variable.VarType.PinCategory.ToString(), *Value);
        }
        for (const USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
        {
            const UPointLightComponent* Light = Cast<UPointLightComponent>(Node->ComponentTemplate);
            Said += FString::Printf(TEXT("%s%s; "), *Node->GetVariableName().ToString(), Light ? *FString::Printf(TEXT(" %g"), Light->Intensity) : TEXT(""));
        }
        TArray<UEdGraph*> Graphs;
        Blueprint->GetAllGraphs(Graphs);
        for (const UEdGraph* Graph : Graphs)
        {
            Said += FString::Printf(TEXT("%s:"), *Graph->GetName());
            for (const UEdGraphNode* Node : Graph->Nodes)
            {
                Said += TEXT(" ") + Node->GetName();
                for (const UEdGraphPin* Pin : Node->Pins)
                {
                    Said += Pin->LinkedTo.Num() > 0 ? FString::Printf(TEXT(".%s-%d"), *Pin->PinName.ToString(), Pin->LinkedTo.Num()) : FString();
                    Said += Pin->PinName == TEXT("InString") ? TEXT("'") + Pin->DefaultValue + TEXT("'") : FString();
                }
            }
            Said += TEXT("; ");
        }
        return Said;
    };
    // The nodes' ids are the scripts' $1 and $2.
    const TArray<FEdit> Edits = {
        {TEXT("a variable"), TEXT(R"((blueprint.edit_variable :edit "add_variable" :blueprintPath "/Game/DAILY/BP_DAILY" :variableName "Speed" :variableType "Float" :defaultValue 3))")},
        {TEXT("a default"), TEXT(R"((blueprint.edit_variable :edit "set_default" :blueprintPath "/Game/DAILY/BP_DAILY" :propertyName "Charge" :propertyValue 4))")},
        {TEXT("another name"), TEXT(R"((blueprint.edit_variable :edit "rename_variable" :blueprintPath "/Game/DAILY/BP_DAILY" :oldName "Charge" :newName "Energy"))")},
        {TEXT("a function"), TEXT(R"((blueprint.add_function :blueprintPath "/Game/DAILY/BP_DAILY" :functionName "Refill"))")},
        {TEXT("a node"), TEXT(R"((blueprint.edit_graph :edit "create_node" :blueprintPath "/Game/DAILY/BP_DAILY" :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString" :posX 1200))")},
        {TEXT("a pin's value"), TEXT(R"((blueprint.edit_graph :edit "set_pin_default_value" :blueprintPath "/Game/DAILY/BP_DAILY" :graphName "EventGraph" :nodeId "$1" :pinName "InString" :value "Hi"))")},
        {TEXT("a wire"), TEXT(R"((blueprint.edit_graph :edit "connect_pins" :blueprintPath "/Game/DAILY/BP_DAILY" :graphName "EventGraph" :fromNodeId "$1" :fromPinName "then" :toNodeId "$2" :toPinName "execute"))")},
        {TEXT("a node deleted"), TEXT(R"((blueprint.delete_node :blueprintPath "/Game/DAILY/BP_DAILY" :graphName "EventGraph" :nodeId "$2"))"), true},
        {TEXT("code"), TEXT(R"x((blueprint.write_graph_from_code :blueprintPath "/Game/DAILY/BP_DAILY" :code "(event EventBeginPlay (Development|PrintString \"Door ready\"))"))x")},
        {TEXT("two components"), TEXT(R"((blueprint.edit_scs :edit "modify" :blueprintPath "/Game/DAILY/BP_DAILY" :compile true :applyAndSave true :operations (list (obj :type "add_component" :componentName "Base" :componentClass "SceneComponent") (obj :type "add_component" :componentName "Bulb" :componentClass "PointLightComponent" :attachTo "Base"))))")},
        {TEXT("a component's value"), TEXT(R"((blueprint.edit_scs :edit "modify" :blueprintPath "/Game/DAILY/BP_DAILY" :compile true :applyAndSave true :operations (list (obj :type "modify_component" :componentName "Lamp" :properties (obj :Intensity 9)))))")},
        {TEXT("a component removed"), TEXT(R"((blueprint.remove_scs_component :blueprintPath "/Game/DAILY/BP_DAILY" :componentName "Lamp"))"), true},
        {TEXT("a variable removed"), TEXT(R"((blueprint.remove_variable :blueprintPath "/Game/DAILY/BP_DAILY" :variableName "Charge"))"), true},
    };
    for (const FEdit& Edit : Edits)
    {
        const FString Script = FString(Edit.Script).Replace(TEXT("$1"), *One).Replace(TEXT("$2"), *Two);
        UndoEach(Daily, {{Edit.What, *Script, Edit.bAsks}}, State);
    }
    return true;
}

bool FMcpDailyUndoLooksTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"(
(material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list
  (obj :edit "add_scalar_parameter" :id "glow" :parameterName "Glow" :defaultValue 2) (obj :edit "add_scalar_parameter" :id "haze" :parameterName "Haze" :defaultValue 1)
  (obj :edit "connect_nodes" :from "$glow" :to "Main.EmissiveColor") (obj :edit "connect_nodes" :from "$haze" :to "Main.Roughness")))
(material.create_material_instance :parentMaterial "/Game/DAILY/M_DAILY" :savePath "/Game/DAILY" :instances (list (obj :name "MI_DAILY") (obj :name "MJ_DAILY")))
(blueprint.edit_widget_blueprint :edit "create" :widgetPath "/Game/DAILY/WBP_DAILY")
(blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :tree (obj :type "CanvasPanel" :name "Root" :children (list (obj :type "TextBlock" :name "Word" :text "READY"))))
)"));
    UMaterial* Material = Daily.Asset<UMaterial>(TEXT("M_"));
    const UMaterialInstanceConstant* Instance = Daily.Asset<UMaterialInstanceConstant>(TEXT("MI_"));
    const UMaterialInstanceConstant* Other = Daily.Asset<UMaterialInstanceConstant>(TEXT("MJ_"));
    const UWidgetBlueprint* Widget = Daily.Asset<UWidgetBlueprint>(TEXT("WBP_"));
    if (Daily.bOff || !TestTrue(TEXT("a material, its two instances and a widget"), Material && Instance && Other && Widget))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("daily undo test")));
    const auto State = [&]
    {
        float Glow = 0.0f;
        Instance->GetScalarParameterValue(FName(TEXT("Glow")), Glow);
        const FExpressionInput* Emissive = Material->GetExpressionInputForProperty(MP_EmissiveColor);
        FString Said = FString::Printf(TEXT("%d nodes, emits %s, blend %d, two-sided %d; instance glows %g with %d of its own, the other has %d;"), Material->GetExpressions().Num(), Emissive ? *GetNameSafe(Emissive->Expression) : TEXT(""),
            int32(Material->BlendMode), int32(Material->TwoSided), Glow, Instance->ScalarParameterValues.Num(), Other->ScalarParameterValues.Num());
        Widget->WidgetTree->ForEachWidget([&Said](UWidget* Each)
        {
            const UCanvasPanelSlot* Place = Cast<UCanvasPanelSlot>(Each->Slot);
            Said += TEXT(" ") + Each->GetName() + (Place ? TEXT(" ") + Place->GetPosition().ToString() : FString());
        });
        return Said;
    };
    UndoEach(Daily, {
        {TEXT("a glow"), TEXT(R"((material.set_material_parameter :parameterKind "scalar" :assetPath "/Game/DAILY/MI_DAILY" :parameterName "Glow" :value 5))")},
        {TEXT("two parameters"), TEXT(R"((material.set_material_parameter :assetPath "/Game/DAILY/MI_DAILY" :parameters (list (obj :parameterName "Glow" :value 6) (obj :parameterName "Haze" :value 0.5))))")},
        {TEXT("one on two"), TEXT(R"((material.set_material_parameter :parameterKind "scalar" :parameterName "Glow" :value 7 :assets (list (obj :assetPath "/Game/DAILY/MI_DAILY") (obj :assetPath "/Game/DAILY/MJ_DAILY"))))")},
        {TEXT("two nodes"), TEXT(R"((material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY" :operations (list (obj :edit "add_vector_parameter" :id "c" :parameterName "Tint" :defaultValue (list 1 0 0 1)) (obj :edit "connect_nodes" :from "$c" :to "Main.EmissiveColor") (obj :edit "set_two_sided" :twoSided true))))")},
        {TEXT("another blend"), TEXT(R"((material.set_material_property :materialProperty "blend_mode" :assetPath "/Game/DAILY/M_DAILY" :blendMode "Masked"))")},
        {TEXT("a widget moved"), TEXT(R"((blueprint.set_widget_layout :layoutProperty "position" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :position (obj :x 120 :y 64)))")},
        {TEXT("a widget renamed"), TEXT(R"((blueprint.edit_widget_blueprint :edit "rename_widget" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :newName "Title"))")},
        {TEXT("more widgets"), TEXT(R"((blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :parentSlot "Root" :tree (obj :type "VerticalBox" :name "Column" :children (list (obj :type "Button" :name "Go")))))")},
    }, State);
    return true;
}
#endif
