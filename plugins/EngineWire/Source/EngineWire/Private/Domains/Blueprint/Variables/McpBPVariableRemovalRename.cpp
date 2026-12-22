#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/Blueprint/McpEngineWarningAccepted.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCallers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintRemoveRenameVariable(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("remove_variable"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_remove_variable"));
    if (Path.IsEmpty()) {
      return true;
    }

    // variableNames: several variables under one consent, one compile and one save (eight
    // removals were sixteen calls, a describe for each consent).
    TArray<FString> VarNames = McpReadVariableNames(LocalPayload);
    if (VarNames.Num() == 0) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("variableName or variableNames required"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    FString LocalNormalized;
    FString LocalLoadError;
    UBlueprint *Blueprint =
        LoadBlueprintAsset(Path, LocalNormalized, LocalLoadError);
    if (!Blueprint) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             LocalLoadError.IsEmpty()
                                 ? TEXT("Failed to load blueprint")
                                 : LocalLoadError,
                             TEXT("BLUEPRINT_NOT_FOUND"));
      return true;
    }

    // Every name must be there, or nothing is removed.
    TArray<FString> Missing;
    TArray<FString> Known;
    McpMatchVariableNames(Blueprint, VarNames, Missing, Known);
    if (Missing.Num() > 0) {
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("Variable not found: %s. Nothing was removed. The Blueprint's variables: %s."),
                          *FString::Join(Missing, TEXT(", ")),
                          Known.Num() > 0 ? *FString::Join(Known, TEXT(", ")) : TEXT("<none>")),
          TEXT("NOT_FOUND"));
      return true;
    }

    // The engine deletes the variable's get and set nodes with it, as the editor does once you confirm; the
    // reply named none of them, so logic they fed went unwired without a word. removedNodes lists them.
    TArray<FString> RemovedNodes;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // The variables and the nodes that go with them are one undo step, as the editor's removal is (the engine's own
    // RemoveMemberVariable records none: its caller does). It left none here, so undo took back the call before it
    // and nothing brought the variables back. It closes before the compile, which reinstances placed actors, and
    // before the save.
    {
      FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Remove Variable")),
                                              EMcpMutationDurability::EditorStateOnly, {Blueprint});
      for (const FString &Name : VarNames) {
        RemovedNodes.Append(McpBlueprintVariableUsers(Blueprint, FName(*Name)));
        FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, FName(*Name));
      }
      FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
      Transaction.DescribeInto(Result);
    }
    McpSafeCompileBlueprint(Blueprint);
    const bool bSaved = SaveLoadedAssetThrottled(Blueprint);

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: %d variable(s) removed from '%s' (saved=%s)"),
           VarNames.Num(), *Path, bSaved ? TEXT("true") : TEXT("false"));

    Result->SetStringField(TEXT("variableName"), VarNames[0]);
    Result->SetArrayField(TEXT("variableNames"), McpHandlerUtils::ToJsonStringArray(VarNames));
    Result->SetArrayField(TEXT("removedNodes"), McpHandlerUtils::ToJsonStringArray(RemovedNodes));
    Result->SetStringField(TEXT("blueprintPath"), LocalNormalized);
    // Add verification data for the blueprint asset
    McpHandlerUtils::AddVerification(Result, Blueprint);
    const TCHAR* Them = VarNames.Num() > 1 ? TEXT("them") : TEXT("it");
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           FString::Printf(TEXT("Removed %s and the %d get/set nodes that used %s (removedNodes)."),
                                           *FString::Join(VarNames, TEXT(", ")), RemovedNodes.Num(), Them), Result);
    return true;
  }

  if (ActionMatchesPattern(TEXT("rename_variable"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_rename_variable"));
    if (Path.IsEmpty()) {
      return true;
    }

    FString OldName;
    LocalPayload->TryGetStringField(TEXT("oldName"), OldName);
    FString NewName;
    LocalPayload->TryGetStringField(TEXT("newName"), NewName);

    if (OldName.IsEmpty() || NewName.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("Missing 'oldName' or 'newName' in payload."),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: blueprint_rename_variable start "
                "RequestId=%s Path=%s OldName=%s NewName=%s"),
           *RequestId, *Path, *OldName, *NewName);

    FString LocalNormalized;
    FString LocalLoadError;
    UBlueprint *Blueprint =
        LoadBlueprintAsset(Path, LocalNormalized, LocalLoadError);
    if (!Blueprint) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             LocalLoadError.IsEmpty()
                                 ? TEXT("Failed to load blueprint")
                                 : LocalLoadError,
                             TEXT("BLUEPRINT_NOT_FOUND"));
      return true;
    }

    const FName OldVarName(*OldName);
    const int32 Index = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, OldVarName);
    const bool bFound = Index != INDEX_NONE;
    // A component is a member variable too (the My Blueprint panel renames both); its graph
    // getters follow the rename.
    USCS_Node *Component = (!bFound && Blueprint->SimpleConstructionScript)
                               ? Blueprint->SimpleConstructionScript->FindSCSNode(OldVarName)
                               : nullptr;

    if (!bFound && !Component) {
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("Neither a variable nor a component named '%s' in this blueprint."),
                          *OldName),
          TEXT("NOT_FOUND"));
      return true;
    }
    const EValidatorResult NameCheck = FKismetNameValidator(Blueprint, OldVarName).IsValid(FName(*NewName));
    if (NameCheck != EValidatorResult::Ok) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                                 INameValidatorInterface::GetErrorString(NewName, NameCheck),
                                 TEXT("NAME_CONFLICT"));
      return true;
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // One undo step for either kind. The engine's rename of a variable records its own; its rename of a component
    // records none (the Components panel wraps it), so that rename left no step and undo took back the call before it.
    // It closes before the compile, which reinstances placed actors, and before the save.
    {
      FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Rename Variable")),
                                              EMcpMutationDurability::EditorStateOnly, {Blueprint});
      if (Component) {
        FBlueprintEditorUtils::RenameComponentMemberVariable(Blueprint, Component, FName(*NewName));
      } else {
        // The engine warns before it renames a variable with a RepNotify function, and takes the function off it. The
        // function does not go by the variable's name, so it is put back: a rename changes no replication.
        const FName RepNotify = Blueprint->NewVariables[Index].RepNotifyFunc;
        const FMcpEngineWarningAccepted Accepted(TEXT("ChangeRepNotifyVariableName_Warning"));
        FBlueprintEditorUtils::RenameMemberVariable(Blueprint, OldVarName, FName(*NewName));
        Blueprint->NewVariables[Index].RepNotifyFunc = RepNotify;
      }
      FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
      Transaction.DescribeInto(Result);
    }
    McpSafeCompileBlueprint(Blueprint);
    const bool bSaved = SaveLoadedAssetThrottled(Blueprint);
    if (!Component && FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, FName(*NewName)) == INDEX_NONE) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                                 FString::Printf(TEXT("The engine did not rename '%s' to '%s'."), *OldName, *NewName), TEXT("RENAME_FAILED"));
      return true;
    }

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: variable renamed from '%s' to '%s' in "
                "'%s' (saved=%s)"),
           *OldName, *NewName, *Path, bSaved ? TEXT("true") : TEXT("false"));

    Result->SetStringField(TEXT("oldName"), OldName);
    Result->SetStringField(TEXT("newName"), NewName);
    Result->SetStringField(TEXT("kind"), Component ? TEXT("component") : TEXT("variable"));
    Result->SetStringField(TEXT("blueprintPath"), LocalNormalized);
    // Add verification data for the blueprint asset
    McpHandlerUtils::AddVerification(Result, Blueprint);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Variable renamed successfully"), Result);
    return true;
  }

  return false;
}
} // namespace McpBlueprintHandlers
