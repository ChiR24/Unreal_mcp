#include "Domains/GAS/McpGASActionRouting.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "EngineWireSubsystem.h"


bool UEngineWireSubsystem::HandleManageGASAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    if (!Payload.IsValid())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("Missing payload."), TEXT("INVALID_PAYLOAD"));
        return true;
    }

    FString SubAction = GetJsonStringField(Payload, TEXT("subAction"));
    if (SubAction.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("Missing 'subAction' in payload."), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    for (const TCHAR* PathField : { TEXT("abilityPath"), TEXT("effectPath"), TEXT("attributeSetPath") })
    {
        if (!BlueprintPath.IsEmpty())
        {
            break;
        }
        BlueprintPath = GetJsonStringField(Payload, PathField);
    }

    McpGASHandlers::FGASRequestContext Context{
        this,
        RequestId,
        RequestingSocket,
        Payload,
        GetJsonStringField(Payload, TEXT("name")),
        GetJsonStringField(Payload, TEXT("path"), TEXT("/Game")),
        BlueprintPath,
        GetJsonStringField(Payload, TEXT("assetPath"))
    };

    if (McpGASHandlers::HandleGASTagRegistry(Context, SubAction) ||
        McpGASHandlers::HandleGASComponents(Context, SubAction) ||
        McpGASHandlers::HandleGASStartingData(Context, SubAction) ||
        McpGASHandlers::HandleGASAttributes(Context, SubAction) ||
        McpGASHandlers::HandleGASAttributeValues(Context, SubAction) ||
        McpGASHandlers::HandleGASAbilityBasics(Context, SubAction) ||
        McpGASHandlers::HandleGASAbilityTags(Context, SubAction) ||
        McpGASHandlers::HandleGASAbilityPolicies(Context, SubAction) ||
        McpGASHandlers::HandleGASEffectsMagnitude(Context, SubAction) ||
        McpGASHandlers::HandleGASEffectModifiers(Context, SubAction) ||
        McpGASHandlers::HandleGASModifierMagnitude(Context, SubAction) ||
        McpGASHandlers::HandleGASEffectsExecutionCues(Context, SubAction) ||
        McpGASHandlers::HandleGASEffectsStackingTags(Context, SubAction) ||
        McpGASHandlers::HandleGASCueNotify(Context, SubAction) ||
        McpGASHandlers::HandleGASInfo(Context, SubAction) ||
        McpGASHandlers::HandleGASLiveState(Context, SubAction) ||
        McpGASHandlers::HandleGASAbilitySets(Context, SubAction) ||
        McpGASHandlers::HandleGASAudit(Context, SubAction))
    {
        return true;
    }

    SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("Unknown GAS subAction: %s"), *SubAction), TEXT("UNKNOWN_SUBACTION"));
    return true;
}
