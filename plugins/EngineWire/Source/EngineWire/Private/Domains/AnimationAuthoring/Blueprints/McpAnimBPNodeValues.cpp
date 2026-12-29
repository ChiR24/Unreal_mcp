#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"
#include "UObject/TextProperty.h"

namespace McpAnimationAuthoring {

TSharedPtr<FJsonObject> HandleBlueprintNodeValueActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
    if (SubAction == TEXT("set_anim_graph_node_value"))
    {
        FString BlueprintPath = NormalizeAnimPath(GetJsonStringField(Params, TEXT("blueprintPath"), TEXT("")));
        FString NodeName = GetJsonStringField(Params, TEXT("nodeName"), TEXT(""));
        if (NodeName.IsEmpty())
        {
            NodeName = GetJsonStringField(Params, TEXT("nodeId"), TEXT(""));
        }
        FString PropertyName = GetJsonStringField(Params, TEXT("propertyName"), TEXT(""));
        bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

        if (NodeName.IsEmpty() || PropertyName.IsEmpty())
        {
            ANIM_ERROR_RESPONSE(TEXT("nodeName (or nodeId) and propertyName are required"), TEXT("MISSING_PARAMETER"));
        }

        UAnimBlueprint* AnimBP = LoadAnimBlueprintOrFail(BlueprintPath, Response);
        if (!AnimBP)
        {
            return Response;
        }

        // The AnimGraph and the graphs under it (a state's graph is where its Sequence Player is), by object name or
        // GUID first: a node asked for by the name create_node reported was not found, and two Sequence Players share a title.
        TArray<UEdGraphNode*> Ambiguous;
        UEdGraphNode* FoundNode = FindAnimGraphNode(AnimBP, NodeName, Ambiguous);
        if (!FoundNode && Ambiguous.Num() > 1)
        {
            TArray<TSharedPtr<FJsonValue>> Candidates;
            for (const UEdGraphNode* Candidate : Ambiguous)
            {
                Candidates.Add(DescribeAnimGraphNode(Candidate));
            }
            Response->SetArrayField(TEXT("candidates"), Candidates);
            ANIM_ERROR_RESPONSE(FString::Printf(TEXT("'%s' names %d nodes; name one by its object name or nodeId (candidates lists them)."), *NodeName, Ambiguous.Num()), TEXT("AMBIGUOUS_NODE"));
        }
        if (!FoundNode)
        {
            Response->SetArrayField(TEXT("nodes"), ListAnimGraphNodes(AnimBP, 60));
            ANIM_ERROR_RESPONSE(FString::Printf(TEXT("Node '%s' not found in the AnimGraph or the graphs under it; nodes lists them (name, nodeId, title, graph)."), *NodeName), TEXT("NODE_NOT_FOUND"));
        }

        // The property, and the memory it lives in: a setting of the embedded Node struct (Alpha, PlayRate, Sequence) is
        // stored in that struct, which is not the graph node the write used to be aimed at.
        void* Container = nullptr;
        FString Missing;
        FProperty* Property = ResolveAnimNodeProperty(FoundNode, PropertyName, Container, Missing);
        if (!Property)
        {
            ANIM_ERROR_RESPONSE(FString::Printf(TEXT("Property '%s' not found on node '%s'"), Missing.IsEmpty() ? *PropertyName : *Missing, *FoundNode->GetName()), TEXT("PROPERTY_NOT_FOUND"));
        }

        // Get the value from params and apply it
        TSharedPtr<FJsonValue> ValueField = Params->TryGetField(TEXT("value"));
        if (!ValueField.IsValid())
        {
            ANIM_ERROR_RESPONSE(TEXT("value parameter is required"), TEXT("MISSING_VALUE"));
        }

        FString Stored;
        FString SetError;
        FString SetErrorCode;
        if (IsAnimPlayerAssetProperty(FoundNode, Property))
        {
            // The animation an asset player plays goes through the node's own setter and is read back from the node.
            if (!SetAnimPlayerAsset(FoundNode, ValueField, Stored, SetError, SetErrorCode))
            {
                ANIM_ERROR_RESPONSE(SetError, SetErrorCode);
            }
        }
        else
        {
            FoundNode->Modify();
            if (!McpBlueprintGraphHandlers::McpWriteNodeField(*FoundNode, Container, Property, ValueField, SetError))
            {
                ANIM_ERROR_RESPONSE(FString::Printf(TEXT("Failed to set property: %s"), *SetError), TEXT("PROPERTY_SET_FAILED"));
            }
            MCP_PROPERTY_EXPORT_TEXT(Property, Stored, Property->ContainerPtrToValuePtr<void>(Container), nullptr, nullptr, PPF_None);
            // A setting shown as a pin (a Two Way Blend's Alpha) is compiled from the pin's default while nothing feeds the
            // pin: the compiler pushes that default over the struct member, so a struct write alone read back here and
            // was gone after the next compile. The value goes to the pin in the pin's own text form (the one the engine
            // fills a new pin from), through the schema's setter, which hands it back to the node; a pin that refuses it
            // would put its old value back at the next compile, so that is an error and not a success. Object and text
            // pins keep their default outside DefaultValue and are left to the struct (asset players have their setter).
            const FStructProperty* NodeStruct = AnimNodeStructProperty(FoundNode);
            const bool bValuePin = !CastField<FObjectPropertyBase>(Property) && !CastField<FTextProperty>(Property);
            UEdGraphPin* Pin = bValuePin && NodeStruct && Container == NodeStruct->ContainerPtrToValuePtr<void>(FoundNode)
                ? FoundNode->FindPin(Property->GetFName(), EGPD_Input) : nullptr;
            FString PinValue;
            if (Pin && Pin->LinkedTo.Num() == 0 && Pin->GetSchema() &&
                FBlueprintEditorUtils::PropertyValueToString_Direct(Property, Property->ContainerPtrToValuePtr<uint8>(Container), PinValue))
            {
                Pin->GetSchema()->TrySetDefaultValue(*Pin, PinValue);
                if (Pin->DefaultValue != PinValue)
                {
                    ANIM_ERROR_RESPONSE(FString::Printf(TEXT("'%s' is shown as a pin on '%s' and the pin did not take %s (it holds %s), so the next compile would put that back."),
                        *Property->GetName(), *FoundNode->GetName(), *PinValue, *Pin->DefaultValue), TEXT("PROPERTY_SET_FAILED"));
                }
            }
        }

        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(AnimBP);
        SaveAnimAsset(AnimBP, bSave);

        Response->SetStringField(TEXT("nodeName"), FoundNode->GetName());
        Response->SetStringField(TEXT("nodeId"), FoundNode->NodeGuid.ToString());
        Response->SetStringField(TEXT("propertyName"), PropertyName);
        Response->SetStringField(TEXT("value"), Stored);
        ANIM_SUCCESS_RESPONSE(FString::Printf(TEXT("Property '%s' set on node '%s' (reads back %s)"), *PropertyName, *FoundNode->GetName(), *Stored));
        return Response;
    }

    return nullptr;
}

} // namespace McpAnimationAuthoring
