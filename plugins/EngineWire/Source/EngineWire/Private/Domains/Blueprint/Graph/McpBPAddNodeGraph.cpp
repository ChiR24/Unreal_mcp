#include "Domains/Blueprint/McpBPActionContext.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "Foundation/BridgeHelpers/Blueprints/McpStandardMacros.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/Blueprint.h"
#include "K2Node_MacroInstance.h"
#include "Kismet2/BlueprintEditorUtils.h"
// UEdGraphPin::DefaultObject for the CreateWidget Class pin written below
// (no UMGEditor header required).
#include "EdGraph/EdGraphPin.h"
// K2Node_DynamicCast is not pulled in by the shared graph-compatibility header.
#include "K2Node_DynamicCast.h"

namespace McpBlueprintHandlers {
UEdGraph *FindOrCreateBlueprintNodeGraph(UBlueprint *BP,
                                         const FString &GraphName) {
  UEdGraph *TargetGraph = nullptr;
  for (UEdGraph *Graph : BP->UbergraphPages) {
    if (Graph && Graph->GetName().Equals(GraphName, ESearchCase::IgnoreCase)) {
      TargetGraph = Graph;
      break;
    }
  }

  if (!TargetGraph) {
    for (UEdGraph *Graph : BP->FunctionGraphs) {
      if (Graph &&
          Graph->GetName().Equals(GraphName, ESearchCase::IgnoreCase)) {
        TargetGraph = Graph;
        break;
      }
    }
  }

  if (!TargetGraph) {
    for (UEdGraph *Graph : BP->MacroGraphs) {
      if (Graph &&
          Graph->GetName().Equals(GraphName, ESearchCase::IgnoreCase)) {
        TargetGraph = Graph;
        break;
      }
    }
  }

  if (!TargetGraph &&
      GraphName.Equals(TEXT("EventGraph"), ESearchCase::IgnoreCase)) {
    TargetGraph = FBlueprintEditorUtils::CreateNewGraph(
        BP, FName(*GraphName), UEdGraph::StaticClass(),
        UEdGraphSchema_K2::StaticClass());
    if (TargetGraph) {
      FBlueprintEditorUtils::AddUbergraphPage(BP, TargetGraph);
    }
  }

  return TargetGraph;
}

UEdGraphNode *CreateBlueprintGraphNode(
    UEdGraph *TargetGraph, UBlueprint *BP, const FString &NodeType,
    const FString &FunctionName, const FString &VariableName,
    const FString &NodeName, const FString &TargetClass,
    FString &OutErrorMessage, FString &OutErrorCode,
    TSharedPtr<FJsonObject> &OutErrorResult) {
  const FString NodeTypeLower = NodeType.ToLower();

  // The input-action family carries its action in a UPROPERTY that must be
  // bound at construction, and this function never sees the payload that
  // names it. Spawning one here yields an "InputAction None" husk that
  // reports success, compiles with "references invalid 'null' action" and can
  // never fire. Refuse, and name the door that does bind it.
  if (NodeTypeLower.Contains(TEXT("inputaction"))) {
    OutErrorResult = McpHandlerUtils::CreateResultObject();
    OutErrorResult->SetStringField(TEXT("error"), TEXT("Input-action nodes bind their action when they are created. Use create_node "
        "with inputActionPath (e.g. nodeType 'EnhancedInputAction', inputActionPath '/Game/Input/IA_Jump'); add_node cannot bind it and would leave a node that never fires."));
    OutErrorMessage = TEXT("Input action node requires create_node");
    OutErrorCode = TEXT("NODE_TYPE_NOT_SUPPORTED");
    return nullptr;
  }

  // Dynamic cast nodes need their TargetType set, otherwise the node is
  // created as a "Bad cast node" with only a wildcard Object pin and no typed
  // "As <Class>" output. Previously DynamicCast fell through to the generic
  // NewObject path below, which never set TargetType, so every cast created
  // over MCP was unusable. Resolve the requested class (Blueprint asset path
  // or native class name) and assign it here.
  if (NodeTypeLower.Contains(TEXT("dynamiccast")) ||
      NodeTypeLower.Contains(TEXT("castto")) ||
      (NodeTypeLower.Contains(TEXT("cast")) && !TargetClass.IsEmpty())) {
    UK2Node_DynamicCast *CastNode =
        NewObject<UK2Node_DynamicCast>(TargetGraph, NAME_None, RF_Transactional);
    if (!CastNode) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorMessage = TEXT("Failed to instantiate cast node");
      OutErrorCode = TEXT("NODE_CREATION_FAILED");
      return nullptr;
    }
    if (TargetClass.IsEmpty()) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorResult->SetStringField(
          TEXT("error"),
          TEXT("DynamicCast node requires a 'targetClass' (Blueprint asset "
               "path like /Game/Blueprints/BP_Cole, or a native class name)."));
      OutErrorMessage = TEXT("targetClass required for cast node");
      OutErrorCode = TEXT("INVALID_ARGUMENT");
      return nullptr;
    }
    UClass *ResolvedTarget = ResolveClassByName(TargetClass);
    if (!ResolvedTarget) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorResult->SetStringField(
          TEXT("error"), FString::Printf(
                             TEXT("Could not resolve targetClass '%s'"),
                             *TargetClass));
      OutErrorMessage = TEXT("Unresolved cast target class");
      OutErrorCode = TEXT("CLASS_NOT_FOUND");
      return nullptr;
    }
    CastNode->TargetType = ResolvedTarget;
    return CastNode;
  }

  // CreateWidget nodes carry the chosen widget class on their "Class" input
  // PIN, not on any UPROPERTY. Without it the node spawns classless and the
  // Blueprint stops compiling ("Spawn node Create Widget must have a class
  // specified"), and the Return Value stays a bare UUserWidget that callers
  // cannot wire to anything specific. Resolve the requested class and write
  // the pin here (no UMGEditor header needed).
  if (NodeTypeLower.Contains(TEXT("createwidget"))) {
    if (TargetClass.IsEmpty()) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorResult->SetStringField(
          TEXT("error"),
          TEXT("CreateWidget node requires a 'targetClass' (Widget Blueprint "
               "asset path like /Game/Widgets/WBP_HUD, or a class name)."));
      OutErrorMessage = TEXT("targetClass required for CreateWidget node");
      OutErrorCode = TEXT("INVALID_ARGUMENT");
      return nullptr;
    }
    UClass *ResolvedWidget = ResolveClassByName(TargetClass);
    if (!ResolvedWidget) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorResult->SetStringField(
          TEXT("error"),
          FString::Printf(
              TEXT("Could not resolve targetClass '%s' for CreateWidget"),
              *TargetClass));
      OutErrorMessage = TEXT("Unresolved CreateWidget target class");
      OutErrorCode = TEXT("CLASS_NOT_FOUND");
      return nullptr;
    }
    // "CreateWidget" is one of the aliases this branch matches on, but it is
    // not a UClass name, so resolving the node class from it always failed and
    // the friendly alias was unusable -- only a verbatim "K2Node_CreateWidget"
    // got through. Fall back to the real node class.
    UClass *WidgetNodeClass = ResolveClassByName(NodeType);
    if (!WidgetNodeClass ||
        !WidgetNodeClass->IsChildOf(UEdGraphNode::StaticClass())) {
      WidgetNodeClass = ResolveClassByName(TEXT("K2Node_CreateWidget"));
    }
    if (!WidgetNodeClass ||
        !WidgetNodeClass->IsChildOf(UEdGraphNode::StaticClass())) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorResult->SetStringField(
          TEXT("error"),
          FString::Printf(
              TEXT("Could not resolve CreateWidget node class from nodeType "
                   "'%s'"),
              *NodeType));
      OutErrorMessage = TEXT("Unresolved CreateWidget node class");
      OutErrorCode = TEXT("UNSUPPORTED_NODE");
      return nullptr;
    }
    UEdGraphNode *WidgetNode =
        NewObject<UEdGraphNode>(TargetGraph, WidgetNodeClass, NAME_None, RF_Transactional);
    if (!WidgetNode) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorMessage = TEXT("Failed to instantiate CreateWidget node");
      OutErrorCode = TEXT("NODE_CREATION_FAILED");
      return nullptr;
    }
    // Allocate the pins here rather than leaving it to the caller, so the
    // Class pin exists to be written; the caller only allocates when the pin
    // list is still empty. Reconstruct afterwards so the Return Value takes
    // the concrete widget type and the exposed-on-spawn pins appear.
    WidgetNode->AllocateDefaultPins();
    UEdGraphPin *ClassPin = WidgetNode->FindPin(TEXT("Class"), EGPD_Input);
    if (!ClassPin) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorResult->SetStringField(
          TEXT("error"),
          FString::Printf(
              TEXT("'%s' has no 'Class' input pin, so the widget class could "
                   "not be set and the node would not compile."),
              *WidgetNodeClass->GetName()));
      OutErrorMessage = TEXT("CreateWidget node has no Class pin");
      OutErrorCode = TEXT("UNSUPPORTED_NODE");
      return nullptr;
    }
    ClassPin->DefaultObject = ResolvedWidget;
    ClassPin->DefaultValue.Reset();
    WidgetNode->ReconstructNode();
    return WidgetNode;
  }

  if (NodeTypeLower.Contains(TEXT("callfunction")) ||
      NodeTypeLower.Contains(TEXT("function"))) {
    // With no name the node was bound to nothing and answered "Node added"; the compile failed on a function None.
    if (FunctionName.IsEmpty()) {
      OutErrorResult = McpHandlerUtils::CreateResultObject();
      OutErrorMessage = TEXT("A CallFunction node needs memberName: the function it calls.");
      OutErrorCode = TEXT("INVALID_ARGUMENT");
      return nullptr;
    }
    UK2Node_CallFunction *FuncNode = NewObject<UK2Node_CallFunction>(TargetGraph, NAME_None, RF_Transactional);
    if (FuncNode) {
      UFunction *FoundFunc = FEngineWire_ResolveFunction(BP, FunctionName);
      // An unresolved name used to fall through and leave a bound-to-nothing
      // node in the graph: the call answered "Node added", and the only sign
      // was a compiler error about a function named "None" further down. Refuse
      // instead, and say where the name was looked for.
      if (!FoundFunc) {
        OutErrorResult = McpHandlerUtils::CreateResultObject();
        OutErrorResult->SetStringField(
            TEXT("error"),
            FString::Printf(
                TEXT("No function named '%s' is callable from '%s'. Member "
                     "functions of another class need create_node with "
                     "memberName plus memberClass (e.g. memberName "
                     "'SetText', memberClass '/Script/UMG.TextBlock')."),
                *FunctionName, *BP->GetName()));
        OutErrorMessage = TEXT("Unresolved function name");
        OutErrorCode = TEXT("FUNCTION_NOT_FOUND");
        return nullptr;
      }
      FuncNode->SetFromFunction(FoundFunc);
    }
    return FuncNode;
  }

  if (NodeTypeLower.Contains(TEXT("variableget")) ||
      NodeTypeLower.Contains(TEXT("getvar")) ||
      NodeTypeLower.Contains(TEXT("variableset")) ||
      NodeTypeLower.Contains(TEXT("setvar"))) {
    return MakeVariableNodeForMcp(BP, TargetGraph, NodeTypeLower, VariableName,
                                  TargetClass, OutErrorMessage, OutErrorCode,
                                  OutErrorResult);
  }

  if (NodeTypeLower.Contains(TEXT("customevent"))) {
    UK2Node_CustomEvent *CustomEvent = NewObject<UK2Node_CustomEvent>(TargetGraph, NAME_None, RF_Transactional);
    if (CustomEvent) {
      // Without a name it was left None, which does not compile: named as the editor names a new one.
      CustomEvent->CustomFunctionName =
          NodeName.IsEmpty() ? FBlueprintEditorUtils::FindUniqueCustomEventName(BP) : FName(*NodeName);
    }
    return CustomEvent;
  }

  // An actor reference or actor-bound event is about one placed actor, bound when it is created, and this function
  // never sees the payload that names it: the node came out "Unknown" / "None (None)" and broke the compile.
  if (NodeTypeLower == TEXT("literal") || NodeTypeLower == TEXT("k2node_literal") ||
      NodeTypeLower.Contains(TEXT("actorboundevent"))) {
    OutErrorResult = McpHandlerUtils::CreateResultObject();
    OutErrorMessage = TEXT("An actor reference or actor-bound event binds its actor when it is created: use create_node "
                           "with nodeType K2Node_Literal or K2Node_ActorBoundEvent plus actorName (and eventName).");
    OutErrorCode = TEXT("NODE_TYPE_NOT_SUPPORTED");
    return nullptr;
  }

  // ForLoop / ForEachLoop / DoOnce / Gate and friends are Blueprint MACROS in
  // the engine StandardMacros library, not UK2Node_* classes. Resolve them
  // through the table create_node uses, so the two doors cannot disagree (this
  // copy once lacked DoN, whose graph is named "Do N").
  if (const FString *MacroName =
          McpBlueprintGraphHandlers::StandardMacroGraphName(NodeType)) {
    if (UEdGraph *Graph = McpFindStandardMacro(*MacroName)) {
      UK2Node_MacroInstance *MacroNode =
          NewObject<UK2Node_MacroInstance>(TargetGraph, NAME_None, RF_Transactional);
      MacroNode->SetMacroGraph(Graph);
      return MacroNode;
    }
  }

  UClass *NodeClass = ResolveClassByName(NodeType);
  if (!NodeClass) {
    // Resolve the documented friendly aliases (Branch, Sequence, Delay, ...)
    // through the same catalog create_node uses, so add_node {nodeType:"Branch"}
    // no longer fails UNSUPPORTED_NODE while create_node succeeds.
    NodeClass = McpBlueprintGraphHandlers::FindNodeClassByName(NodeType);
  }
  // A concrete graph node class only: an abstract one (K2Node) was the editor's abstract-class ensure in NewObject and
  // a node of no use, and another class's default object was read as a node's by the graph check.
  if (NodeClass && (!NodeClass->IsChildOf(UEdGraphNode::StaticClass()) || NodeClass->HasAnyClassFlags(CLASS_Abstract))) {
    NodeClass = nullptr;
  }
  const FString Mismatch = McpBlueprintGraphHandlers::DescribeGraphMismatch(NodeClass, TargetGraph);
  if (NodeClass && Mismatch.IsEmpty()) {
    return NewObject<UEdGraphNode>(TargetGraph, NodeClass, NAME_None, RF_Transactional);
  }
  if (!Mismatch.IsEmpty()) {
    OutErrorResult = McpHandlerUtils::CreateResultObject();
    OutErrorMessage = Mismatch;
    OutErrorCode = TEXT("NODE_NOT_ALLOWED_IN_GRAPH");
    return nullptr;
  }

  // A node type naming a stock function (PrintString, Delay), as create_node takes it: add_node refused it.
  if (UFunction *Common = McpBlueprintGraphHandlers::FindCommonFunction(NodeType)) {
    UK2Node_CallFunction *FuncNode = NewObject<UK2Node_CallFunction>(TargetGraph, NAME_None, RF_Transactional);
    FuncNode->SetFromFunction(Common);
    return FuncNode;
  }
  OutErrorResult = McpHandlerUtils::CreateResultObject();
  OutErrorResult->SetStringField(TEXT("error"), FString::Printf(TEXT("Unsupported nodeType: %s"), *NodeType));
  OutErrorMessage = TEXT("Unsupported node type (and class lookup failed)");
  OutErrorCode = TEXT("UNSUPPORTED_NODE");
  return nullptr;
}
}
