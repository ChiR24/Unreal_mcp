#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/Blueprint/McpBlueprintUndoStep.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"

namespace {
// The Blueprint this action edits when the edit keeps no undo step of its own. Such a handler calls Modify() on what it
// changes, as the editor's code does inside the transaction the editor opens around it; none was open here, so undo
// took back the call before it and a failed script's rollback left the edit in place. The other edits record a step
// themselves, under the editor's title for it; the rest read, make an asset or compile.
UBlueprint *SubjectOfHandedStep(const McpBlueprintHandlers::FBlueprintActionContext &Context) {
  static const TCHAR *const Edits[] = {
      TEXT("set_variable_flags"), TEXT("set_variable_metadata"), TEXT("set_variable_type"), TEXT("set_default"),
      TEXT("set_blueprint_parent_class"), TEXT("implement_interface"), TEXT("add_event"), TEXT("remove_event"),
      TEXT("remove_function"), TEXT("add_construction_script"), TEXT("edit_timeline"), TEXT("add_node")};
  for (const TCHAR *Edit : Edits) {
    if (McpBlueprintHandlers::ActionMatchesPattern(Context, Edit)) {
      FString Normalized, Error;
      return LoadBlueprintAsset(McpBlueprintHandlers::ResolveBlueprintRequestedPath(Context.LocalPayload), Normalized, Error);
    }
  }
  return nullptr;
}
} // namespace

bool UEngineWireSubsystem::HandleBlueprintAction(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  McpBlueprintHandlers::FBlueprintActionContext Context =
      McpBlueprintHandlers::BuildBlueprintActionContext(
          *this, RequestId, Action, Payload, RequestingSocket);
  UE_LOG(LogEngineWireSubsystem, Verbose,
         TEXT("HandleBlueprintAction invoked: RequestId=%s RawAction=%s CleanAction=%s Lower=%s"),
         *RequestId, *Action, *Context.CleanAction, *Context.Lower);

  using FBlueprintRoute = bool (*)(const McpBlueprintHandlers::FBlueprintActionContext &);
  static const FBlueprintRoute Routes[] = {
      McpBlueprintHandlers::HandleBlueprintModifyScs,
      McpBlueprintHandlers::HandleBlueprintScsWrappers,
      McpBlueprintHandlers::HandleBlueprintSetVariableMetadata,
      McpBlueprintHandlers::HandleBlueprintAddConstructionScript,
      McpBlueprintHandlers::HandleBlueprintAddVariable,
      McpBlueprintHandlers::HandleBlueprintSetDefaultLiteral,
      McpBlueprintHandlers::HandleBlueprintRemoveRenameVariable,
      McpBlueprintHandlers::HandleBlueprintRetypeReparent,
      McpBlueprintHandlers::HandleBlueprintVariableFlags,
      McpBlueprintHandlers::HandleBlueprintAddEvent,
      McpBlueprintHandlers::HandleBlueprintRemoveEvent,
      McpBlueprintHandlers::HandleBlueprintAddFunction,
      McpBlueprintHandlers::HandleBlueprintRemoveFunction,
      McpBlueprintHandlers::HandleBlueprintImplementInterface,
      McpBlueprintHandlers::HandleBlueprintEditTimeline,
      McpBlueprintHandlers::HandleBlueprintAddBehaviour,
      McpBlueprintHandlers::HandleBlueprintAddControls,
      McpBlueprintHandlers::HandleBlueprintAddRespawn,
      McpBlueprintHandlers::HandleBlueprintAddHealthHud,
      McpBlueprintHandlers::HandleBlueprintAddCounterHud,
      McpBlueprintHandlers::HandleBlueprintAddGameOver,
      McpBlueprintHandlers::HandleBlueprintAddHint,
      McpBlueprintHandlers::HandleBlueprintDigitalTwin,
      McpBlueprintHandlers::HandleBlueprintCompile,
      McpBlueprintHandlers::HandleBlueprintCreateExists,
      McpBlueprintHandlers::HandleBlueprintConvertActors,
      McpBlueprintHandlers::HandleBlueprintGet,
      McpBlueprintHandlers::HandleBlueprintAddNode,
      McpBlueprintHandlers::HandleBlueprintEnsureProbe,
      McpBlueprintHandlers::HandleBlueprintSetMetadata,
      McpBlueprintHandlers::HandleBlueprintStructMakeBreakNodes,
      McpBlueprintHandlers::HandleScsAddComponent,
      McpBlueprintHandlers::HandleScsGet,
  };

  const FMcpBlueprintHandOver Step(SubjectOfHandedStep(Context), Context.CleanAction,
                                   ActionMatchesPattern(Context, TEXT("set_default")) ? &McpRecordClassDefaults : nullptr);
  for (FBlueprintRoute Route : Routes) {
    if (Route(Context)) {
      return true;
    }
  }

  SendAutomationError(
      RequestingSocket, RequestId,
      FString::Printf(TEXT("Unknown blueprint action: %s"), *Context.CleanAction),
      TEXT("UNKNOWN_ACTION"));
  return true;
}
