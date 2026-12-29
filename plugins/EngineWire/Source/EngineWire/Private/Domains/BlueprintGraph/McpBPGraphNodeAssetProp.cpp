#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "AnimGraphNode_Base.h"
#include "Core/Compatibility/McpAnimGraphNodeCompat.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintGraphHandlers
{
namespace
{
// Why the Path just written to a Property Access node is no good: it leads nowhere, so the output has no type. A second node
// tells, one without a wire: a wired output keeps the type of its wire, whatever the path. Empty for every other field, and
// for a Path that was emptied.
FString DescribeLostPath(const UEdGraphNode& Node, const FProperty& Written)
{
    if (Node.GetClass()->GetName() != TEXT("K2Node_PropertyAccess") || Written.GetFName() != TEXT("Path"))
    {
        return FString();
    }
    UEdGraphNode* Probe = NewObject<UEdGraphNode>(Node.GetGraph(), Node.GetClass(), NAME_None, RF_Transient);
    Written.CopyCompleteValue_InContainer(Probe, &Node);
    Probe->AllocateDefaultPins();
    const UEdGraphPin* Value = Probe->FindPin(TEXT("Value"), EGPD_Output);
    const bool bTyped = Value && Value->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard;
    Probe->MarkAsGarbage();
    const TArray<FString>& Path = *Written.ContainerPtrToValuePtr<TArray<FString>>(&Node);
    return bTyped || Path.Num() == 0 ? FString() : FString::Printf(
        TEXT("%s leads to nothing this node can read, so its Value output would have no type; the path was not set. Each "
             "entry names a variable, or a function with no inputs that returns a value: the first one of this Animation "
             "Blueprint, each next one of what the entry before it gives ([\"TryGetPawnOwner\", \"BaseEyeHeight\"])."),
        *FString::Join(Path, TEXT(".")));
}
} // namespace

// set_node_property previously reached only the handful of fields every
// UEdGraphNode shares (comment, position, enabled state), so the thing a caller
// most often wants to set -- WHICH asset a node plays -- was unreachable. An
// AnimGraph sequence or blend space player created through create_node came out
// empty and stayed empty: the Blueprint compiled clean, the character simply
// never animated, and nothing in the reply said why.
//
// Anim nodes keep their payload in an FAnimNode_* struct member ("Node" on most,
// "BlendNode" on a Two Way Blend: the engine names it, GetFNodeProperty), so the
// name the caller gives ("Sequence", "BlendSpace") lives one level down. Look on
// the node itself first, then inside that struct.
bool McpTrySetNodeAssetPropertyForMcp(UEdGraphNode* TargetNode,
                                      const FString& PropertyName,
                                      const TSharedPtr<FJsonValue>& Given,
                                      FString* OutRefusal)
{
    if (!TargetNode || PropertyName.IsEmpty())
    {
        return false;
    }
    const FName Wanted(*PropertyName);
    FString Why;
    const auto Refuse = [OutRefusal, &Why]
    {
        if (OutRefusal)
        {
            *OutRefusal = Why;
        }
        return false;
    };
    if (FProperty* Own = TargetNode->GetClass()->FindPropertyByName(Wanted))
    {
        const FMcpKeptValue Before(*Own, TargetNode);
        if (ApplyJsonValueToProperty(TargetNode, Own, Given, Why))
        {
            Why = DescribeLostPath(*TargetNode, *Own);
            if (!Why.IsEmpty())
            {
                Before.PutBack();
                return Refuse();
            }
            TargetNode->ReconstructNode();
            return true;
        }
    }
    const UAnimGraphNode_Base* AnimNode = Cast<UAnimGraphNode_Base>(TargetNode);
    FStructProperty* NodeStruct = McpAnimNodeProperty(AnimNode);
    FProperty* Member = NodeStruct && NodeStruct->Struct ? NodeStruct->Struct->FindPropertyByName(Wanted) : nullptr;
    if (!Member)
    {
        return Refuse();
    }
    void* StructAddress = NodeStruct->ContainerPtrToValuePtr<void>(TargetNode);
    const FMcpKeptValue Before(*Member, StructAddress);
    if (!ApplyJsonValueToProperty(StructAddress, Member, Given, Why))
    {
        return Refuse();
    }
    // A setting shown as a pin is compiled from the pin's default while nothing feeds the pin, and ReconstructNode
    // carries the old pin's default over: a struct write alone was gone after the next compile. Object and text pins
    // keep their default outside DefaultValue and are left to the struct.
    UEdGraphPin* Pin = !CastField<FObjectPropertyBase>(Member) && !CastField<FTextProperty>(Member)
        ? TargetNode->FindPin(Member->GetFName(), EGPD_Input) : nullptr;
    FString PinValue;
    if (Pin && Pin->LinkedTo.Num() == 0 && Pin->GetSchema() &&
        FBlueprintEditorUtils::PropertyValueToString_Direct(Member, Member->ContainerPtrToValuePtr<uint8>(StructAddress), PinValue))
    {
        Pin->GetSchema()->TrySetDefaultValue(*Pin, PinValue);
        if (Pin->DefaultValue != PinValue)
        {
            Before.PutBack();
            Why = FString::Printf(TEXT("'%s' is shown as a pin on '%s' and the pin did not take %s (it holds %s), so the next compile would put that back; nothing was changed."),
                *Member->GetName(), *TargetNode->GetName(), *PinValue, *Pin->DefaultValue);
            return Refuse();
        }
    }
    TargetNode->ReconstructNode();
    return true;
}
} // namespace McpBlueprintGraphHandlers
