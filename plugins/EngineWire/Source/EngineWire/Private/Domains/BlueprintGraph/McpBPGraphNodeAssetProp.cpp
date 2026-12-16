#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "AnimGraphNode_Base.h"
#include "Core/Compatibility/McpAnimGraphNodeCompat.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintGraphHandlers
{
namespace
{
// Assign one reflected property, loading an asset by path for object fields and
// falling back to the property's own text import for everything else.
bool AssignReflectedValue(FProperty* Prop, void* Container, UObject* Owner,
                          const FString& Value)
{
    if (!Prop)
    {
        return false;
    }
    void* Address = Prop->ContainerPtrToValuePtr<void>(Container);
    if (FObjectPropertyBase* ObjectProp = CastField<FObjectPropertyBase>(Prop))
    {
        UObject* Loaded =
            StaticLoadObject(ObjectProp->PropertyClass, nullptr, *Value);
        if (!Loaded)
        {
            return false;
        }
        ObjectProp->SetObjectPropertyValue(Address, Loaded);
        return true;
    }
    return MCP_PROPERTY_IMPORT_TEXT(Prop, *Value, Address, Owner, PPF_None) != nullptr;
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
                                      const FString& Value,
                                      FString* OutRefusal)
{
    if (!TargetNode || PropertyName.IsEmpty())
    {
        return false;
    }
    UClass* NodeClass = TargetNode->GetClass();
    const FName Wanted(*PropertyName);
    if (AssignReflectedValue(NodeClass->FindPropertyByName(Wanted), TargetNode,
                             TargetNode, Value))
    {
        TargetNode->ReconstructNode();
        return true;
    }
    const UAnimGraphNode_Base* AnimNode = Cast<UAnimGraphNode_Base>(TargetNode);
    FStructProperty* NodeStruct = McpAnimNodeProperty(AnimNode);
    FProperty* Member = NodeStruct && NodeStruct->Struct ? NodeStruct->Struct->FindPropertyByName(Wanted) : nullptr;
    if (!Member)
    {
        return false;
    }
    void* StructAddress = NodeStruct->ContainerPtrToValuePtr<void>(TargetNode);
    FString Before;
    FBlueprintEditorUtils::PropertyValueToString_Direct(Member, Member->ContainerPtrToValuePtr<uint8>(StructAddress), Before);
    if (!AssignReflectedValue(Member, StructAddress, TargetNode, Value))
    {
        return false;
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
            MCP_PROPERTY_IMPORT_TEXT(Member, *Before, Member->ContainerPtrToValuePtr<void>(StructAddress), TargetNode, PPF_None);
            if (OutRefusal)
            {
                *OutRefusal = FString::Printf(TEXT("'%s' is shown as a pin on '%s' and the pin did not take %s (it holds %s), so the next compile would put that back; nothing was changed."),
                    *Member->GetName(), *TargetNode->GetName(), *PinValue, *Pin->DefaultValue);
            }
            return false;
        }
    }
    TargetNode->ReconstructNode();
    return true;
}
} // namespace McpBlueprintGraphHandlers
