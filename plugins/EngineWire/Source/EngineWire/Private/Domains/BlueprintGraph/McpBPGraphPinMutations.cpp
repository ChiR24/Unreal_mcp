#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Domains/BlueprintGraph/PinMutations/McpBPGraphPinGrowth.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/BlueprintGraph/PinMutations/McpBPGraphPinLinkReport.h"
#include "EdGraph/EdGraphSchema.h"
#include "Foundation/McpOwnTransaction.h"
#include "K2Node_VariableSet.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "Core/Security/McpCodeRunningCalls.h"

namespace McpBlueprintGraphHandlers
{
static bool ConnectPins(FActionContext& Context)
{
    if (Context.SubAction != TEXT("connect_pins"))
    {
        return false;
    }

    const FString FromNodeId = McpGetFirstStringField(
        Context.Payload, {TEXT("fromNodeId"), TEXT("fromNode"),
                          TEXT("sourceNodeGuid"), TEXT("sourceNodeId"),
                          TEXT("sourceNode"), TEXT("nodeId")});
    const FString FromPinName = McpGetFirstStringField(
        Context.Payload, {TEXT("fromPinName"), TEXT("fromPin"),
                          TEXT("sourcePinName"), TEXT("sourcePin"),
                          TEXT("outputPin"), TEXT("sourceOutputPin"),
                          TEXT("pinName")});
    const FString ToNodeId = McpGetFirstStringField(
        Context.Payload, {TEXT("toNodeId"), TEXT("toNode"),
                          TEXT("targetNodeGuid"), TEXT("targetNodeId"),
                          TEXT("targetNode")});
    const FString ToPinName = McpGetFirstStringField(
        Context.Payload, {TEXT("toPinName"), TEXT("toPin"),
                          TEXT("targetPinName"), TEXT("targetPin"),
                          TEXT("inputPin")});

    UEdGraphNode* FromNode = Context.FindNode(FromNodeId);
    UEdGraphNode* ToNode = Context.FindNode(ToNodeId);
    if (!FromNode || !ToNode)
    {
        // Name the endpoint that missed: "source or target" left the caller
        // re-checking an id that was fine.
        Context.SendError(
            FString::Printf(TEXT("Could not find the %s node '%s' in this graph. Use a node's nodeGuid (an "
                                 "unambiguous prefix of 8+ hex characters also works) or its node name; "
                                 "inspect_graph info \"graph\" lists them."),
                            !FromNode ? TEXT("source") : TEXT("target"), !FromNode ? *FromNodeId : *ToNodeId),
            TEXT("NODE_NOT_FOUND"));
        return true;
    }

    // Opened once both nodes are found (a missing one left the Blueprint marked changed), and before FindOrGrowPin,
    // which may add a pin; a pin that is not there cancels it, as create_node cancels.
    UPackage* Package = Context.Blueprint->GetOutermost();
    const bool bWasDirty = Package->IsDirty();
    FMcpOwnTransaction Transaction(FText::FromString(TEXT("Connect Blueprint Pins"))); // its Drop() leaves a batch's step whole
    Context.Blueprint->Modify();
    Context.TargetGraph->Modify();
    FromNode->Modify();
    ToNode->Modify();
    if (FromNode->Pins.Num() == 0)
    {
        UE_LOG(
            LogEngineWireSubsystem,
            Warning,
            TEXT("connect_pins: FromNode '%s' has no pins, calling AllocateDefaultPins"),
            *FromNode->GetName());
        FromNode->AllocateDefaultPins();
    }
    if (ToNode->Pins.Num() == 0)
    {
        UE_LOG(
            LogEngineWireSubsystem,
            Warning,
            TEXT("connect_pins: ToNode '%s' has no pins, calling AllocateDefaultPins"),
            *ToNode->GetName());
        ToNode->AllocateDefaultPins();
    }

    TSet<FGuid> OriginalPins;
    for (UEdGraphNode* Node : {FromNode, ToNode}) for (UEdGraphPin* Pin : Node->Pins) if (Pin) OriginalPins.Add(Pin->PinId);
    const auto RefuseGrowth = [&]() {
        for (UEdGraphNode* Node : {FromNode, ToNode}) McpBlueprintBehaviour::Detail::RemoveGrownPins(*Node, OriginalPins);
        TSet<FGuid> Remaining;
        for (UEdGraphNode* Node : {FromNode, ToNode}) for (UEdGraphPin* Pin : Node->Pins) if (Pin) Remaining.Add(Pin->PinId);
        if (Remaining.Num() != OriginalPins.Num()) return;
        for (const FGuid& Id : Remaining) if (!OriginalPins.Contains(Id)) return;
        Transaction.Drop();
        if (!bWasDirty) Package->SetDirtyFlag(false);
    };
    UEdGraphPin* FromPin = FindOrGrowPin(Context, FromNode, FromPinName);
    UEdGraphPin* ToPin = FindOrGrowPin(Context, ToNode, ToPinName);
    if (!FromPin || !ToPin)
    {
        // The pin that missed and the pins its node shows: both nodes' lists, every hidden pin included, ended
        // "Key, ." and went to the log twice as warnings.
        const UEdGraphNode* Missed = FromPin ? ToNode : FromNode;
        TArray<FString> Names;
        for (const UEdGraphPin* Pin : Missed->Pins)
        {
            if (Pin && !Pin->bHidden)
            {
                Names.Add(Pin->PinName.ToString());
            }
        }
        RefuseGrowth();
        Context.SendError(
            FString::Printf(TEXT("No %s pin '%s' on '%s'. Its pins: %s."), FromPin ? TEXT("target") : TEXT("source"),
                            FromPin ? *ToPinName : *FromPinName, *Missed->GetName(), *FString::Join(Names, TEXT(", "))),
            TEXT("PIN_NOT_FOUND"));
        return true;
    }

    // A Set node's value pin carries the variable's name but is its INPUT. Named as the source of a
    // link into another input it can only mean the node's one output of that type (Output_Get).
    if (FromPin->Direction == EGPD_Input && ToPin->Direction == EGPD_Input && FromNode->IsA<UK2Node_VariableSet>())
    {
        TArray<UEdGraphPin*> SameTypeOutputs;
        for (UEdGraphPin* Pin : FromNode->Pins)
        {
            if (Pin && Pin->Direction == EGPD_Output && Pin->PinType == FromPin->PinType) SameTypeOutputs.Add(Pin);
        }
        if (SameTypeOutputs.Num() == 1) FromPin = SameTypeOutputs[0];
    }

    // Wired outside an Animation Blueprint, a Property Access node closes the editor at the compile. None is made there, but
    // an earlier version left some, and a caller goes on with the node it had.
    FString Why, Code = TEXT("NODE_NOT_ALLOWED_IN_GRAPH");
    for (const UEdGraphNode* Node : {FromNode, ToNode}) if (Node->GetClass()->GetName() == TEXT("K2Node_PropertyAccess")) Why = DescribeGraphMismatch(Node->GetClass(), Context.TargetGraph);
    // A wire into a call that runs code (Python, a console command, a program) chooses what it runs, or when.
    if (!Why.IsEmpty() || McpCodeRunningCalls::RefuseInput(FromPin, Why, Code) || McpCodeRunningCalls::RefuseInput(ToPin, Why, Code))
    {
        RefuseGrowth();
        Context.SendError(Why, Code);
        return true;
    }

    // Snapshot node GUIDs so we can detect an auto-inserted conversion node.
    // When the pin types differ but an autocast exists, the schema silently
    // spawns a conversion node (e.g. real->int Truncate) inside
    // TryCreateConnection and still returns true. Surfacing it stops the caller
    // from unknowingly accepting a precision/semantic change.
    TSet<FGuid> NodeGuidsBefore;
    NodeGuidsBefore.Reserve(Context.TargetGraph->Nodes.Num());
    for (UEdGraphNode* ExistingNode : Context.TargetGraph->Nodes)
    {
        if (ExistingNode)
        {
            NodeGuidsBefore.Add(ExistingNode->NodeGuid);
        }
    }

    // A pin that holds one link (an exec output, a data input) drops its old one without a word.
    const TArray<UEdGraphPin*> FromBefore = FromPin->LinkedTo;
    const TArray<UEdGraphPin*> ToBefore = ToPin->LinkedTo;
    const UEdGraphSchema* Schema = Context.TargetGraph->GetSchema();
    if (!Schema->TryCreateConnection(FromPin, ToPin))
    {
        // Say why, and where the node's outputs are: "schema rejection" alone left
        // a caller who named a Set node's value INPUT as the source guessing, when
        // its output is Output_Get.
        const FPinConnectionResponse Response = Schema->CanCreateConnection(FromPin, ToPin);
        FString Outputs;
        for (const UEdGraphPin* Pin : FromNode->Pins)
        {
            if (Pin && Pin->Direction == EGPD_Output) Outputs += (Outputs.IsEmpty() ? TEXT("") : TEXT(", ")) + Pin->PinName.ToString();
        }
        Context.SendError(
            FString::Printf(TEXT("Cannot connect %s (%s %s) to %s (%s %s): %s. Outputs of '%s': %s."),
                *FromPin->PinName.ToString(), FromPin->Direction == EGPD_Input ? TEXT("input") : TEXT("output"),
                *FromPin->PinType.PinCategory.ToString(), *ToPin->PinName.ToString(),
                ToPin->Direction == EGPD_Input ? TEXT("input") : TEXT("output"), *ToPin->PinType.PinCategory.ToString(),
                Response.Message.IsEmpty() ? TEXT("the graph schema refused the link") : *Response.Message.ToString(),
                *FromNode->GetName(), Outputs.IsEmpty() ? TEXT("none") : *Outputs),
            TEXT("CONNECTION_FAILED"));
        if (FromPin->LinkedTo == FromBefore && ToPin->LinkedTo == ToBefore && NodeGuidsBefore.Num() == Context.TargetGraph->Nodes.Num()) RefuseGrowth();
        return true;
    }

    // A node present now but not before == the auto-inserted conversion node.
    UEdGraphNode* ConversionNode = nullptr;
    for (UEdGraphNode* MaybeNew : Context.TargetGraph->Nodes)
    {
        if (MaybeNew && !NodeGuidsBefore.Contains(MaybeNew->NodeGuid))
        {
            ConversionNode = MaybeNew;
            break;
        }
    }

    FBlueprintEditorUtils::MarkBlueprintAsModified(Context.Blueprint);
    SaveLoadedAssetThrottled(Context.Blueprint);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    if (ConversionNode)
    {
        Result->SetBoolField(TEXT("conversionInserted"), true);
        Result->SetStringField(
            TEXT("conversionNodeId"), ConversionNode->NodeGuid.ToString());
        Result->SetStringField(
            TEXT("conversionNodeTitle"),
            ConversionNode->GetNodeTitle(ENodeTitleType::ListView).ToString());
        Result->SetStringField(
            TEXT("note"),
            TEXT("Pin types differed; an automatic conversion node was inserted "
                 "between the pins (possible precision/semantic change)."));
    }
    // "Pins connected." with an identical dataDigest for every call was no
    // evidence at all: a caller could not tell which pins were linked, or
    // whether the link survived. Read it back off the graph.
    // Through an inserted conversion node the pins are linked by way of it: connected false read as a failed link, and
    // wiring it again added a second conversion node.
    const auto LinkedToNode = [ConversionNode](const UEdGraphPin *Pin) {
      return ConversionNode && Pin->LinkedTo.ContainsByPredicate(
                                   [ConversionNode](const UEdGraphPin *Other) { return Other && Other->GetOwningNode() == ConversionNode; });
    };
    Result->SetBoolField(TEXT("connected"), FromPin->LinkedTo.Contains(ToPin) || (LinkedToNode(FromPin) && LinkedToNode(ToPin)));
    Result->SetStringField(TEXT("sourcePinName"), FromPin->GetName());
    Result->SetStringField(TEXT("targetPinName"), ToPin->GetName());
    Result->SetStringField(TEXT("sourcePinType"), FromPin->PinType.PinCategory.ToString());
    Result->SetStringField(TEXT("targetPinType"), ToPin->PinType.PinCategory.ToString());
    McpReportPinLinkChanges(Result, FromPin, ToPin, FromBefore, ToBefore);
    McpHandlerUtils::AddVerification(Result, Context.Blueprint);
    Context.SendResponse(
        ConversionNode ? TEXT("Pins connected (conversion node inserted).")
                       : FString::Printf(TEXT("Connected %s -> %s."),
                                         *FromPin->GetName(), *ToPin->GetName()),
        Result);
    return true;
}

static bool BreakPinLinks(FActionContext& Context)
{
    if (Context.SubAction != TEXT("break_pin_links"))
    {
        return false;
    }

    const FString NodeId = McpGetFirstStringField(Context.Payload, {TEXT("nodeId"), TEXT("nodeGuid")});
    const FString PinName = GetJsonStringField(Context.Payload, TEXT("pinName"));
    UEdGraphNode* TargetNode = Context.FindNode(NodeId);
    if (!TargetNode)
    {
        Context.SendNodeNotFound(NodeId);
        return true;
    }

    UEdGraphPin* Pin = Context.FindPin(TargetNode, PinName);
    if (!Pin)
    {
        Context.SendError(
            FString::Printf(TEXT("No pin named '%s'. Pins on this node: %s."),
                *PinName, *McpDescribeNodePins(TargetNode)),
            TEXT("PIN_NOT_FOUND"));
        return true;
    }

    // The pins it was wired to, named in the reply: "Pin links broken." also answered a pin with no links, and a
    // refused call had already dirtied the Blueprint, whose transaction opened before the node was found.
    TArray<FString> Linked;
    for (const UEdGraphPin* Other : Pin->LinkedTo)
    {
        if (Other && Other->GetOwningNode())
        {
            Linked.Add(FString::Printf(TEXT("%s.%s"), *Other->GetOwningNode()->NodeGuid.ToString(), *Other->PinName.ToString()));
        }
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetNumberField(TEXT("brokenLinks"), Linked.Num());
    Result->SetArrayField(TEXT("disconnectedFrom"), McpHandlerUtils::ToJsonStringArray(Linked));
    if (Linked.Num() == 0)
    {
        McpHandlerUtils::AddVerification(Result, Context.Blueprint);
        McpHandlerUtils::MarkNoAssetsChanged(Result);
        Context.SendResponse(FString::Printf(TEXT("Pin '%s' had no links; nothing changed."), *PinName), Result);
        return true;
    }

    const FScopedTransaction Transaction(FText::FromString(TEXT("Break Blueprint Pin Links")));
    Context.Blueprint->Modify();
    Context.TargetGraph->Modify();
    TargetNode->Modify();
    Context.TargetGraph->GetSchema()->BreakPinLinks(*Pin, true);
    FBlueprintEditorUtils::MarkBlueprintAsModified(Context.Blueprint);
    SaveLoadedAssetThrottled(Context.Blueprint);

    McpHandlerUtils::AddVerification(Result, Context.Blueprint);
    Context.SendResponse(FString::Printf(TEXT("Broke %d link(s) of pin '%s'."), Linked.Num(), *PinName), Result);
    return true;
}

bool HandlePinMutationAction(FActionContext& Context)
{
    return ConnectPins(Context) ||
           BreakPinLinks(Context) ||
           SetPinDefaultValue(Context);
}
}
