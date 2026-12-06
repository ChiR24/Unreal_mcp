// set_variable_flags: a member variable's checkboxes in its Details panel (Transient, SaveGame, Config Variable, Advanced
// Display, Deprecated), set as the panel sets them, then the Blueprint compiled and saved. Every flag is checked before
// any is written; Config is refused on object references, as the panel and UHT refuse it.
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintVariableFlags(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (!ActionMatchesPattern(TEXT("set_variable_flags"))) {
    return false;
  }
  const FString VarName = GetJsonStringField(LocalPayload, TEXT("variableName"));
  static const TCHAR *const Flags[] = {TEXT("transient"), TEXT("saveGame"), TEXT("config"), TEXT("advancedDisplay"), TEXT("deprecated")};
  bool bAny = false;
  for (const TCHAR *Flag : Flags) bAny |= LocalPayload->HasTypedField<EJson::Boolean>(Flag);
  if (VarName.IsEmpty() || !bAny) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
        TEXT("variableName and at least one of transient, saveGame, config, advancedDisplay, deprecated (true or false) are required"), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  const FString Path = RequireBlueprintPath(Context, TEXT("blueprint_set_variable_flags"));
  if (Path.IsEmpty()) {
    return true;
  }
  FString Normalized, LoadError;
  UBlueprint *Blueprint = LoadBlueprintAsset(Path, Normalized, LoadError);
  if (!Blueprint) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, LoadError.IsEmpty() ? TEXT("Failed to load blueprint") : LoadError, TEXT("BLUEPRINT_NOT_FOUND"));
    return true;
  }
  const FName Name(*VarName);
  const int32 Index = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, Name);
  if (Index == INDEX_NONE) {
    TArray<FString> Known;
    for (const FBPVariableDescription &Var : Blueprint->NewVariables) Known.Add(Var.VarName.ToString());
    Bridge.SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("Variable not found: %s. The Blueprint's variables: %s."), *VarName, Known.Num() ? *FString::Join(Known, TEXT(", ")) : TEXT("<none>")),
        TEXT("NOT_FOUND"));
    return true;
  }
  bool bValue = false;
  const FEdGraphPinType &Type = Blueprint->NewVariables[Index].VarType;
  const bool bObject = Type.PinCategory == UEdGraphSchema_K2::PC_Object || Type.PinCategory == UEdGraphSchema_K2::PC_Interface ||
                       Type.PinCategory == UEdGraphSchema_K2::PC_Class || Type.PinCategory == UEdGraphSchema_K2::PC_SoftObject ||
                       Type.PinCategory == UEdGraphSchema_K2::PC_SoftClass;
  if (LocalPayload->TryGetBoolField(TEXT("config"), bValue) && bValue && bObject) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("%s is an object reference, which cannot be a config variable."), *VarName), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  TArray<FString> Changed;
  if (LocalPayload->TryGetBoolField(TEXT("transient"), bValue)) { FBlueprintEditorUtils::SetVariableTransientFlag(Blueprint, Name, bValue); Changed.Add(TEXT("transient")); }
  if (LocalPayload->TryGetBoolField(TEXT("saveGame"), bValue)) { FBlueprintEditorUtils::SetVariableSaveGameFlag(Blueprint, Name, bValue); Changed.Add(TEXT("saveGame")); }
  if (LocalPayload->TryGetBoolField(TEXT("advancedDisplay"), bValue)) { FBlueprintEditorUtils::SetVariableAdvancedDisplayFlag(Blueprint, Name, bValue); Changed.Add(TEXT("advancedDisplay")); }
  if (LocalPayload->TryGetBoolField(TEXT("deprecated"), bValue)) { FBlueprintEditorUtils::SetVariableDeprecatedFlag(Blueprint, Name, bValue); Changed.Add(TEXT("deprecated")); }
  if (LocalPayload->TryGetBoolField(TEXT("config"), bValue)) {
    // As the panel's Config Variable checkbox: the flag on the variable, then the class rebuilt.
    Blueprint->Modify();
    FBPVariableDescription &Var = Blueprint->NewVariables[Index];
    Var.PropertyFlags = bValue ? (Var.PropertyFlags | CPF_Config) : (Var.PropertyFlags & ~CPF_Config);
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    Changed.Add(TEXT("config"));
  }
  McpSafeCompileBlueprint(Blueprint);
  const uint64 After = Blueprint->NewVariables[FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, Name)].PropertyFlags;
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetStringField(TEXT("variableName"), VarName);
  Result->SetArrayField(TEXT("changed"), McpHandlerUtils::ToJsonStringArray(Changed));
  TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
  Read->SetBoolField(TEXT("transient"), (After & CPF_Transient) != 0);
  Read->SetBoolField(TEXT("saveGame"), (After & CPF_SaveGame) != 0);
  Read->SetBoolField(TEXT("config"), (After & CPF_Config) != 0);
  Read->SetBoolField(TEXT("advancedDisplay"), (After & CPF_AdvancedDisplay) != 0);
  Read->SetBoolField(TEXT("deprecated"), (After & CPF_Deprecated) != 0);
  Result->SetObjectField(TEXT("flags"), Read);
  const bool bCompiled = Blueprint->Status != BS_Error, bSaved = SaveLoadedAssetThrottled(Blueprint);
  Result->SetBoolField(TEXT("compiled"), bCompiled);
  Result->SetBoolField(TEXT("saved"), bSaved);
  Result->SetStringField(TEXT("blueprintPath"), Normalized.IsEmpty() ? Path : Normalized);
  McpHandlerUtils::AddVerification(Result, Blueprint);
  Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                FString::Printf(TEXT("%s: %s set; %s, %s"), *VarName, *FString::Join(Changed, TEXT(", ")),
                                                bCompiled ? TEXT("compiled") : TEXT("the Blueprint does not compile"), bSaved ? TEXT("saved") : TEXT("not saved")), Result);
  return true;
}
} // namespace McpBlueprintHandlers
