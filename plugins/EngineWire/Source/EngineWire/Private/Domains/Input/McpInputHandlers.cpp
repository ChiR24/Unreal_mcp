#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpOptionalModule.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"

#include "Domains/Input/McpInputActionRouting.h"
#include "Domains/Input/McpInputAssetResolve.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpOwnTransaction.h"

#include "Modules/ModuleManager.h"

namespace
{
// The asset an edit changes: the mapping context it names, else the action. The handlers call Modify() on it, which
// recorded nothing with no transaction open. Null for the reads and for a mapping's switch in the running game.
UObject* EditedInputAsset(const FString& SubAction, const TSharedPtr<FJsonObject>& Payload)
{
    if (SubAction == TEXT("enable_input_mapping") || SubAction.StartsWith(TEXT("get_")) || SubAction.StartsWith(TEXT("audit_")))
    {
        return nullptr;
    }
    FString Normalized;
    UObject* Context = McpInputHandlers::LoadInputObjectAsset(GetJsonStringField(Payload, TEXT("contextPath")), Normalized);
    return Context ? Context : McpInputHandlers::LoadInputObjectAsset(GetJsonStringField(Payload, TEXT("actionPath")), Normalized);
}
}

bool UEngineWireSubsystem::HandleInputAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // The handler table calls this only through manage_input's sub-route: a payload whose subAction an input list holds.
    const FString SubAction = McpConsolidatedActions::GetPayloadSubAction(Payload);

    UE_LOG(LogEngineWireSubsystem, Log,
        TEXT("HandleInputAction: %s"), *SubAction);

    if (!McpInputHandlers::IsLegacyInputMappingAction(SubAction) && !McpLoadOptionalModule(TEXT("EnhancedInput")))
    {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("EnhancedInput plugin is not enabled in this project. Enable the Enhanced Input plugin to use Input features."),
            TEXT("ENHANCEDINPUT_PLUGIN_NOT_ENABLED"));
        return true;
    }

    using namespace McpInputHandlers;
    if (IsLegacyInputMappingAction(SubAction))
    {
        return HandleLegacyInputMapping(*this, RequestId, SubAction, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("create_input_action"))
    {
        return HandleCreateInputAction(*this, RequestId, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("create_input_mapping_context"))
    {
        return HandleCreateInputMappingContext(*this, RequestId, Payload, RequestingSocket);
    }
    const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Input: ") + SubAction), EditedInputAsset(SubAction, Payload));
    if (SubAction == TEXT("add_mapping") || SubAction == TEXT("map_input_action"))
    {
        return HandleAddInputMapping(*this, RequestId, SubAction, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("remove_mapping"))
    {
        return HandleRemoveInputMapping(*this, RequestId, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("set_input_trigger"))
    {
        return HandleSetInputTrigger(*this, RequestId, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("set_input_modifier"))
    {
        return HandleSetInputModifier(*this, RequestId, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("enable_input_mapping"))
    {
        return HandleEnableInputMapping(*this, RequestId, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("get_input_info"))
    {
        return HandleGetInputInfo(*this, RequestId, Payload, RequestingSocket);
    }
    if (SubAction == TEXT("audit_input"))
    {
        return HandleAuditInput(*this, RequestId, Payload, RequestingSocket);
    }

    SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("Unknown sub-action: %s"), *SubAction),
        TEXT("UNKNOWN_ACTION"));
    return true;
}
