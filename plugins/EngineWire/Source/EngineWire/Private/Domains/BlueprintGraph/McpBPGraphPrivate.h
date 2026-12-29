#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPActorBinding.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "K2Node.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UObjectIterator.h"
#include "Foundation/GraphLayout/McpGraphOverlap.h"

class UK2Node_CallFunction;
class UK2Node_Variable;

namespace McpBlueprintGraphHandlers
{

// The classes other than Class that declare a Blueprint-callable Wanted, as a
// retry hint; empty when none does.
FString DescribeDeclaringClasses(UClass* Class, const FString& Wanted);

// "Function 'X' not found" named nothing that WOULD work, so every miss cost a
// round trip of guessing. Two things are worth saying: the reflected names that
// look like what was asked for, and - the case that bites hardest - that the
// name is a PROPERTY, which is a VariableGet/VariableSet node, not a function.
FString SuggestMemberFix(UClass* Class, const FString& Wanted);

// Why a variable a node names was not found: the component of the Blueprint whose property it is, with the class and
// the wire such a node takes, else how another class's member is read.
FString DescribeMissingVariable(const UBlueprint* Blueprint, const FString& Name, const FString& MemberClass);

struct FActionContext
{
    UEngineWireSubsystem* Subsystem = nullptr;
    FString RequestId;
    TSharedPtr<FJsonObject> Payload;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket;
    FString SubAction;
    UBlueprint* Blueprint = nullptr;
    UEdGraph* TargetGraph = nullptr;
    // No compile at response time: a build_graph step (half-wired states are
    // expected mid-batch, so the batch compiles once at the end) or a read.
    bool bDeferCompile = false;
    // When set, a success reply goes here instead of to the socket: the level Blueprint door runs a graph edit on
    // its level Blueprint and answers through its own level-save rule.
    TFunction<void(const FString&, const TSharedPtr<FJsonObject>&)> OnSuccess;
    // A variable node whose memberClass names a class takes that class's member, read from the object wired into its Target
    // pin, even when the Blueprint's own class derives from it: a level Blueprint is an Actor, and the level door's reference
    // to a placed actor feeds that pin.
    bool bExternalVariableMember = false;

    void SendError(const FString& Message, const FString& ErrorCode) const;
    void SendErrorWithDetails(
        const FString& Message,
        const FString& ErrorCode,
        const TSharedPtr<FJsonObject>& Details) const;
    void SendResponse(
        const FString& Message,
        const TSharedPtr<FJsonObject>& Result) const;
    // Names the Blueprint the edit ran on (blueprintPath, unless the reply already carries its assetPath), so the
    // receipt has its handle. bChanged also lists it under changedAssets, which the receipt reads as changed.
    void NameBlueprint(const TSharedPtr<FJsonObject>& Result, bool bChanged) const;

    UEdGraphNode* FindNode(const FString& Id) const;
    // The nodes of every graph with this GUID, or with this start of it. bByName takes a node's name too, for a refusal to
    // say which graphs have one, never to act on: K2Node_IfThenElse_0 is another node in every graph.
    TArray<UEdGraphNode*> FindNodesAnywhere(const FString& Id, bool bByName = false) const;
    void SendNodeNotFound(const FString& Id) const;
    UEdGraphPin* FindPin(UEdGraphNode* Node, const FString& PinName) const;

    template <typename NodeCreatorType, typename NodeType>
    void FinalizeNode(
        NodeCreatorType& NodeCreator,
        NodeType* NewNode,
        float X,
        float Y) const
    {
        if (!NewNode)
        {
            SendError(
                TEXT("Failed to create node (unsupported type or internal error)."),
                TEXT("CREATE_FAILED"));
            return;
        }

        NewNode->NodePosX = X;
        NewNode->NodePosY = Y;
        NodeCreator.Finalize();
        FinishCreatedNode(NewNode, X, Y);
    }

    // The node is in the graph at (X, Y): refuse it on an overlap (pulled back out, with coordinates), else mark the
    // Blueprint changed, save and reply with nodeGuid and where it landed; ExtraFields (a node's own, such as
    // nodeClass) follow nodeName.
    void FinishCreatedNode(UEdGraphNode* NewNode, float X, float Y, const TSharedPtr<FJsonObject>& ExtraFields = nullptr) const;
};

// Loads the Blueprint and the graph the payload names; bRequireGraph false lets a read of every graph go on without one.
bool PrepareBlueprintAndGraph(FActionContext& Context, bool bRequireGraph = true);
bool HandleListNodeTypes(FActionContext& Context);
bool HandleFindFunctions(FActionContext& Context);
bool HandleNodeCreationAction(FActionContext& Context);
bool HandlePinMutationAction(FActionContext& Context);
bool SetPinDefaultValue(FActionContext& Context);
// A read-only (const reference or required) pin's literal, set on a MakeLiteral
// node wired into it; sends the reply. RemoveNodeWithLiterals drops a node and
// the MakeLiteral nodes feeding only it.
bool FeedReadOnlyPinLiteral(FActionContext& Context, UEdGraphNode& TargetNode, UEdGraphPin& Pin, const FString& Value);
void RemoveNodeWithLiterals(UBlueprint* Blueprint, UEdGraphNode* Node);
bool HandleNodeMutationAction(FActionContext& Context);
// ApplyJsonValueToProperty for a graph node's own field (Container: the node, or a struct or list entry in it), for every
// way to write one. A Property Access node's Path that leads nowhere is put back and refused with the reason; one that
// leads somewhere makes the node anew.
bool McpWriteNodeField(UEdGraphNode& Node, void* Container, FProperty* Property, const TSharedPtr<FJsonValue>& Given, FString& OutError);
// Sets a reflected node field (e.g. an AnimGraph player's Sequence/BlendSpace)
// by name, loading an asset path for object properties; a field that is a list
// (a Property Access node's Path) takes one. A setting an AnimGraph
// node shows as an unlinked pin gets the pin default too; when the pin refuses
// the value, or a Path leads nowhere, false comes back with OutRefusal saying so
// (the node keeps its old value).
bool McpTrySetNodeAssetPropertyForMcp(UEdGraphNode* TargetNode,
                                      const FString& PropertyName,
                                      const TSharedPtr<FJsonValue>& Given,
                                      FString* OutRefusal = nullptr);
bool HandleNodeQueryAction(FActionContext& Context);
bool HandleNodeDetailAction(FActionContext& Context);
// build_graph: runs a list of the single-step edits above in one request.
bool HandleGraphBatchAction(FActionContext& Context);

// CallFunction, K2Node_CallFunction or FunctionCall: the nodeType node creation and the build_graph pre-check both
// read as a function call.
bool IsCallFunctionType(const FString& NodeType);
// The function a CallFunction step names: on memberClass (else the one library
// declaring it), or on the Blueprint's own class and the stock libraries. Shared
// by node creation and the build_graph pre-check so the two cannot disagree.
UFunction* ResolveGraphCallFunction(UBlueprint* Blueprint, const FString& MemberName,
                                    const FString& MemberClass, UClass*& OutResolvedClass);
// A call node's function from memberClass and targetClass; OutOutputClass is the class a DeterminesOutputType
// pin (GetAllActorsOfClass's ActorClass) takes, OutOwnerClass the class the function was looked up on.
UFunction* ResolveCallNodeFunction(UBlueprint* Blueprint, const TSharedPtr<FJsonObject>& Payload, const FString& MemberName,
                                   FString& OutOwnerClass, FString& OutOutputClass, UClass*& OutResolvedClass);
// That class, checked against the pin before any node exists (bOutRefused: the error is sent), and set on the new
// node so its result pin takes the class.
UClass* ResolveOutputClass(FActionContext& Context, const UFunction& Function, const FString& ClassText, bool& bOutRefused);
void ApplyOutputClass(UK2Node_CallFunction& Node, const UFunction& Function, UClass* OutputClass);
// Why a CallFunction name did not resolve: an unresolved memberClass, else the member hint.
FString DescribeMissingFunction(UBlueprint* Blueprint, const FString& MemberName,
                                const FString& MemberClass, UClass* ResolvedClass);
UClass* FindNodeClassByName(const FString& NodeType);
// The stock function a friendly node type names (PrintString, Delay, MakeVector, ...), as create_node takes it.
UFunction* FindCommonFunction(const FString& NodeType);
// Empty when a node of NodeClass can go in Graph; else why not, for a NODE_NOT_ALLOWED_IN_GRAPH refusal.
FString DescribeGraphMismatch(UClass* NodeClass, const UEdGraph* Graph);
// The StandardMacros graph a nodeType names (ForLoop, DoOnce, DoN -> "Do N" ...), or null.
const FString* StandardMacroGraphName(const FString& NodeType);
// pinSubType, container and a map's valueType on a pin descriptor (McpBPGraphQueries.cpp).
void AddPinTypeFields(const TSharedPtr<FJsonObject>& PinObject, const FEdGraphPinType& PinType);
// One pin as JSON for every graph read: pinName, direction, pinType and its type fields, linkedTo (each far node's id,
// pin and title) and the default fields (McpBPGraphQueries.cpp).
TSharedPtr<FJsonObject> MakePinObject(UEdGraphPin* Pin);
// defaultValue / defaultTextValue / defaultObjectPath, only on a visible input nothing is wired to.
void AddPinDefaultFields(const TSharedPtr<FJsonObject>& PinObject, const UEdGraphPin& Pin);

bool TryCreateCommonFunctionNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y);
// VariableGet, GetVariable or K2Node_VariableGet, any case (the Set forms set
// bOutIsSet). Shared by create_node and the build_graph pre-check.
bool ParseVariableNodeType(const FString& NodeType, bool& bOutIsSet);
// Graph's function's local variable Name, or null (McpBPGraphVariableNodes.cpp); whether any function of Blueprint has one.
const FBPVariableDescription* FindLocalVariable(const UEdGraph* Graph, FName Name);
bool HasLocalVariable(const UBlueprint* Blueprint, FName Name);
// Adds the names of an add_function step's localVariables to Declared (the build_graph pre-check).
void AddDeclaredLocalVariables(const FJsonObject& Step, TSet<FName>& Declared);
// The class a memberClass names: a native class name, a class path or a Blueprint asset path; null when none.
UClass* ResolveMemberClass(const FString& MemberClassName);
// The property a variable node names: VariableName on MemberClassName when given (a placed actor's component is
// PointLightComponent on PointLight), else Blueprint's own variable (bOutOwnVariable, no property yet) or one its
// generated, skeleton or parent class has. Null and no own variable when nothing matches; OutOwner is then
// memberClass's class (null when it names none), the class a caller can list members of.
FProperty* ResolveVariableMember(UBlueprint* Blueprint, FName VariableName, const FString& MemberClassName,
                                 UClass*& OutOwner, bool& bOutOwnVariable);
// Points Node at it, before its pins exist: a self member when Blueprint's class has it, else a member of Owner,
// read from the object wired into the node's Target pin; bExternalMember takes the Owner member even when Blueprint's class
// derives from Owner (create_node on a level Blueprint for the level door, FActionContext::bExternalVariableMember).
// Shared by create_node and add_node.
void SetVariableReference(UK2Node_Variable& Node, UBlueprint* Blueprint, FProperty* Property, UClass* Owner,
                          bool bOwnVariable, FName VariableName, bool bExternalMember = false);
// Why Blueprint cannot read (or, bWrite, write) Property, as its compile would refuse it: not Blueprint-visible,
// private to another Blueprint, or read-only. Empty when it can, and for a null Property (an uncompiled own variable).
FString DescribeVariableAccess(const UBlueprint* Blueprint, const FProperty* Property, bool bWrite);
bool TryCreateVariableNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y);
bool TryCreateFunctionOrEventNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y);
bool TryCreateCustomEventNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y);
// A cast node for every spelling that asks for one (Cast, CastTo<Class>, DynamicCast, K2Node_DynamicCast): the class from
// targetClass (or memberClass, nodeClass, widgetType, or the CastTo suffix), `pure` read on each. Replies on its own.
void CreateCastNode(FActionContext& Context, const FString& NodeType, float X, float Y);
bool TryCreateSpecialNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y);
bool TryCreateEnhancedInputNode(
    FActionContext& Context,
    UClass* NodeClass,
    float X,
    float Y);
bool TryCreateConstructObjectNode(
    FActionContext& Context,
    UClass* NodeClass,
    float X,
    float Y);
// Switch on Enum and the other nodes that build their pins from an Enum property, seeded from enumPath.
bool TryCreateEnumNode(FActionContext& Context, UClass* NodeClass, float X, float Y);
// A level Blueprint's actor-bound event or actor reference, bound to actorName (and eventName) before its pins exist.
bool TryCreateLevelActorNode(FActionContext& Context, UClass* NodeClass, float X, float Y);
bool TryCreateSubsystemNode(
    FActionContext& Context,
    UClass* NodeClass,
    float X,
    float Y);
void CreateDynamicNode(
    FActionContext& Context,
    const FString& NodeType,
    float X,
    float Y);
}
