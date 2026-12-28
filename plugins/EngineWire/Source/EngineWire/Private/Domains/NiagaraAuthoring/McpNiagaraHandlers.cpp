#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "Foundation/HandlerUtils/McpOptionalModule.h"
#include "Foundation/McpOwnTransaction.h"
#include "Safety/McpSafeOperationsAssetDelete.h"

bool UEngineWireSubsystem::HandleManageNiagaraAuthoringAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // Reached only from manage_effect (McpEffectHandlers.cpp), which passes this action and a payload carrying the
    // sub-action.
    if (!McpLoadOptionalModule(TEXT("NiagaraEditor")))
    {
        SendAutomationError(
            RequestingSocket,
            RequestId,
            TEXT("NiagaraEditor plugin is not enabled in this project. Enable the Niagara plugin to use Niagara VFX features."),
            TEXT("NIAGARAEDITOR_PLUGIN_NOT_ENABLED"));
        return true;
    }

    const FString SubAction = GetJsonStringField(Payload, TEXT("subAction"));

    McpNiagaraAuthoringHandlers::FActionContext Context =
        McpNiagaraAuthoringHandlers::MakeActionContext(this, RequestId, Payload, RequestingSocket);
    Context.SubAction = SubAction;
    if (!McpNiagaraAuthoringHandlers::ValidateCommonFields(Context))
    {
        return true;
    }

    if (McpNiagaraAuthoringHandlers::HandleInfoValidationAction(Context, SubAction)) return true;

    // Every other sub-action edits a system, emitter or material: one undo step, taken back when the call is refused
    // after it changed something (edits used to be applied with no undo step, some with no Modify at all). Making a new
    // asset is none, as with every other creator: undone, the engine counts the new object as garbage while its file stays.
    TOptional<FMcpOwnTransaction> Step;
    if (!SubAction.StartsWith(TEXT("create_")))
    {
        Step.Emplace(FText::FromString(FString::Printf(TEXT("Niagara: %s"), *SubAction)));
    }
    const auto Dispatch = [&Context, &SubAction]()
    {
        using namespace McpNiagaraAuthoringHandlers;
        return HandleSystemEmitterAction(Context, SubAction) || HandleFixedModuleAction(Context, SubAction) ||
               HandleRendererAction(Context, SubAction) || HandleParameterAction(Context, SubAction) ||
               HandleDynamicInputAction(Context, SubAction) || HandleDataInterfaceAction(Context, SubAction) ||
               HandleEventAction(Context, SubAction) || HandleSimulationAction(Context, SubAction) ||
               HandleScalabilityAction(Context, SubAction);
    };
    const bool bHandled = Dispatch();
    if (bHandled && Context.bRefused)
    {
        if (Step) Step->Undo();
        // A new system, emitter, effect type or script refused after its package was made (a failed build or save)
        // stayed in memory, and on disk when an earlier save went through: removed, so a retry finds the name free.
        if (UPackage* Made = Context.NewPackageName.IsEmpty() ? nullptr : FindPackage(nullptr, *Context.NewPackageName))
        {
            const FString ShortName = FPackageName::GetShortName(Context.NewPackageName);
            if (FindObject<UObject>(Made, *ShortName))
            {
                McpSafeOperations::McpDeleteAssetAndFile(Context.NewPackageName + TEXT(".") + ShortName);
            }
            else
            {
                // Nothing was made in it: the empty package is let go.
                Made->ClearDirtyFlag();
                Made->MarkAsGarbage();
            }
        }
    }
    else if (Step)
    {
        bHandled ? Step->Keep() : Step->Drop();
    }
    if (bHandled) return true;

    SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("Unknown subAction: %s"), *SubAction), TEXT("INVALID_SUBACTION"));
    return true;
}
