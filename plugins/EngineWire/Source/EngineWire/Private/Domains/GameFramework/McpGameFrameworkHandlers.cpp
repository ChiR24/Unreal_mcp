#include "Domains/GameFramework/McpGameFrameworkContext.h"
#include "Foundation/Blueprint/McpBlueprintUndoStep.h"

bool UEngineWireSubsystem::HandleManageGameFrameworkAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    McpGameFrameworkHandlers::FActionContext Context =
        McpGameFrameworkHandlers::MakeActionContext(this, RequestId, Payload, RequestingSocket);

    if (!McpGameFrameworkHandlers::ValidateCommonFields(Context))
    {
        return true;
    }

    // An edit of a game mode writes its class defaults: one undo step, which none of the handlers opened. A create makes
    // the Blueprint and a get reads it.
    const bool bEdits = !Context.GameModeBlueprint.IsEmpty() && !Context.SubAction.StartsWith(TEXT("create_")) &&
                        !Context.SubAction.StartsWith(TEXT("get_"));
    const FMcpBlueprintHandOver Step(bEdits ? McpGameFrameworkHandlers::LoadBlueprintFromPath(Context.GameModeBlueprint) : nullptr,
                                     Context.SubAction, &McpRecordClassDefaults);

    if (McpGameFrameworkHandlers::HandleCoreClassAction(Context)) return true;
    if (McpGameFrameworkHandlers::HandleGameModeConfigAction(Context)) return true;
    if (McpGameFrameworkHandlers::HandlePlayerFlowAction(Context)) return true;
    if (McpGameFrameworkHandlers::HandleInfoAction(Context)) return true;

    Context.SendError(
        FString::Printf(TEXT("Unknown subAction: %s"), *Context.SubAction),
        TEXT("UNKNOWN_SUBACTION"));
    return true;
}
