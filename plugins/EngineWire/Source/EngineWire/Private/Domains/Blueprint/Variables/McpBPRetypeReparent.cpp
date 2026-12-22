// set_variable_type and set_blueprint_parent_class: a member variable's type as the My Blueprint panel's type picker changes it
// (its get and set nodes follow, links that no longer fit are broken), and the Blueprint's parent class as Class Settings
// reparents it. Both compile and save; what no longer fits shows as the Blueprint's compile errors (compiled false).
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "Foundation/Blueprint/McpEngineWarningAccepted.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"

namespace McpBlueprintHandlers {
namespace {
UBlueprint *LoadTarget(const FBlueprintActionContext &Context, const TCHAR *ActionName, FString &OutPath) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  OutPath = RequireBlueprintPath(Context, ActionName);
  if (OutPath.IsEmpty()) {
    return nullptr;
  }
  FString Normalized, LoadError;
  UBlueprint *Blueprint = LoadBlueprintAsset(OutPath, Normalized, LoadError);
  if (!Blueprint) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, LoadError.IsEmpty() ? TEXT("Failed to load blueprint") : LoadError,
                               TEXT("BLUEPRINT_NOT_FOUND"));
  }
  OutPath = Normalized.IsEmpty() ? OutPath : Normalized;
  return Blueprint;
}

void Finish(const FBlueprintActionContext &Context, UBlueprint *Blueprint, const FString &Path, TSharedPtr<FJsonObject> Result,
            const FString &Message) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
  // A new type can break the links of the nodes that use the variable, a new parent the calls into the old one.
  FString CompileError;
  McpSafeCompileBlueprint(Blueprint, &CompileError);
  Result->SetBoolField(TEXT("compiled"), Blueprint->Status != BS_Error);
  Result->SetBoolField(TEXT("saved"), SaveLoadedAssetThrottled(Blueprint));
  Result->SetStringField(TEXT("blueprintPath"), Path);
  McpHandlerUtils::AddVerification(Result, Blueprint);
  Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                Blueprint->Status != BS_Error ? Message
                                    : Message + TEXT(" WARNING: the Blueprint does not compile: ") + CompileError, Result);
}
} // namespace

bool HandleBlueprintRetypeReparent(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("set_variable_type"))) {
    const FString VarName = GetJsonStringField(LocalPayload, TEXT("variableName"));
    const FString VarType = GetJsonStringField(LocalPayload, TEXT("variableType"));
    const McpBlueprintUtils::FTypeResolutionResult Resolved = McpBlueprintUtils::ResolvePinType(VarType);
    if (VarName.IsEmpty() || !Resolved.bSuccess) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
          VarName.IsEmpty() ? FString(TEXT("variableName required")) : FString::Printf(TEXT("Type '%s' rejected: %s"), *VarType, *Resolved.OutError),
          VarName.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("TYPE_RESOLUTION_FAILED"));
      return true;
    }
    FString Path;
    UBlueprint *Blueprint = LoadTarget(Context, TEXT("blueprint_set_variable_type"), Path);
    if (!Blueprint) {
      return true;
    }
    const int32 Index = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, FName(*VarName));
    if (Index == INDEX_NONE) {
      TArray<FString> Known;
      for (const FBPVariableDescription &Var : Blueprint->NewVariables) Known.Add(Var.VarName.ToString());
      Bridge.SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("Variable not found: %s. The Blueprint's variables: %s."), *VarName, Known.Num() ? *FString::Join(Known, TEXT(", ")) : TEXT("<none>")),
          TEXT("NOT_FOUND"));
      return true;
    }
    const FEdGraphPinType Was = Blueprint->NewVariables[Index].VarType;
    {
      const FMcpEngineWarningAccepted Accepted(TEXT("ChangeVariableType_Warning")); // asked when any node uses it
      FBlueprintEditorUtils::ChangeMemberVariableType(Blueprint, FName(*VarName), Resolved.PinType);
    }
    if (Blueprint->NewVariables[Index].VarType != Resolved.PinType) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("The engine did not take type '%s' for %s, which is still %s. Nothing was changed."), *VarType, *VarName,
                          *UEdGraphSchema_K2::TypeToText(Was).ToString()), TEXT("TYPE_NOT_CHANGED"));
      return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("variableName"), VarName);
    Result->SetStringField(TEXT("previousType"), UEdGraphSchema_K2::TypeToText(Was).ToString());
    Result->SetStringField(TEXT("variableType"), UEdGraphSchema_K2::TypeToText(Blueprint->NewVariables[Index].VarType).ToString());
    Finish(Context, Blueprint, Path, Result, FString::Printf(TEXT("%s is now %s."), *VarName, *Result->GetStringField(TEXT("variableType"))));
    return true;
  }
  if (ActionMatchesPattern(TEXT("set_blueprint_parent_class"))) {
    const FString ParentName = GetJsonStringField(LocalPayload, TEXT("parentClass"));
    UClass *Parent = ParentName.IsEmpty() ? nullptr : ResolveClassByName(ParentName);
    if (!Parent) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("parentClass '%s' resolves to no class."), *ParentName),
                                 TEXT("CLASS_NOT_FOUND"));
      return true;
    }
    FString Path;
    UBlueprint *Blueprint = LoadTarget(Context, TEXT("blueprint_set_blueprint_parent_class"), Path);
    if (!Blueprint) {
      return true;
    }
    // As the Class Settings picker offers them: a class a Blueprint can be made from, of the same kind (an actor stays an
    // actor, a widget a widget: edit_widget_blueprint reparents those), and never this Blueprint's own class or a child of it.
    const UClass *Old = Blueprint->ParentClass;
    const TCHAR *Refusal = nullptr;
    if (!FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent)) Refusal = TEXT("a class no Blueprint can be made from");
    else if (Blueprint->GeneratedClass && Parent->IsChildOf(Blueprint->GeneratedClass)) Refusal = TEXT("this Blueprint's own class or a child of it");
    else if (Old && Old->IsChildOf(AActor::StaticClass()) != Parent->IsChildOf(AActor::StaticClass())) Refusal = TEXT("not of the same kind (an actor Blueprint keeps an actor parent, any other a non-actor one)");
    else if (Old && Old->IsChildOf(UUserWidget::StaticClass())) Refusal = TEXT("a widget's parent: use edit_widget_blueprint set_parent_class");
    if (Refusal) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("%s cannot be %s's parent: %s."), *Parent->GetName(),
                                 *Blueprint->GetName(), Refusal), TEXT("INVALID_PARENT_CLASS"));
      return true;
    }
    Blueprint->Modify();
    Blueprint->ParentClass = Parent;
    FBlueprintEditorUtils::RefreshAllNodes(Blueprint);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("previousParentClass"), GetPathNameSafe(Old));
    Result->SetStringField(TEXT("parentClass"), Parent->GetPathName());
    Finish(Context, Blueprint, Path, Result, FString::Printf(TEXT("%s now derives from %s."), *Blueprint->GetName(), *Parent->GetName()));
    return true;
  }
  return false;
}
} // namespace McpBlueprintHandlers
