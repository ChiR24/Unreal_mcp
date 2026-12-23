#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintHandlers {
TArray<FString> McpReadVariableNames(const TSharedPtr<FJsonObject> &Payload) {
  TArray<FString> Names;
  const TArray<TSharedPtr<FJsonValue>> *NameList = nullptr;
  if (Payload.IsValid() && Payload->TryGetArrayField(TEXT("variableNames"), NameList)) {
    for (const TSharedPtr<FJsonValue> &Name : *NameList) {
      if (Name.IsValid() && Name->Type == EJson::String && !Name->AsString().IsEmpty()) {
        Names.AddUnique(Name->AsString());
      }
    }
  }
  FString Single;
  if (Payload.IsValid() && Payload->TryGetStringField(TEXT("variableName"), Single) && !Single.IsEmpty()) {
    Names.AddUnique(Single);
  }
  return Names;
}

void McpMatchVariableNames(const UBlueprint *Blueprint, TArray<FString> &InOutNames, TArray<FString> &OutMissing,
                           TArray<FString> &OutKnown) {
  for (const FBPVariableDescription &Desc : Blueprint->NewVariables) {
    OutKnown.Add(Desc.VarName.ToString());
  }
  for (FString &Name : InOutNames) {
    const FString *Match = OutKnown.FindByPredicate([&Name](const FString &Candidate) {
      return Candidate.Equals(Name, ESearchCase::IgnoreCase);
    });
    if (Match) {
      Name = *Match;
    } else {
      OutMissing.Add(Name);
    }
  }
}

TArray<FString> McpWriteVariableMetadata(UBlueprint *Blueprint, const TArray<FName> &Variables, const FJsonObject &Metadata) {
  TArray<FString> Applied;
  for (const auto &Pair : Metadata.Values) {
    if (!Pair.Value.IsValid()) {
      continue;
    }
    const FString Value = McpHandlerUtils::JsonValueToString(Pair.Value);
    const FName Key = FEngineWire_ResolveMetadataKey(FString(*Pair.Key));
    // The category the panels sort by is the variable's own: metadata of that name was written beside it, and the
    // variable stayed where it was. An entry left by that is taken out, or the compile puts it over the category.
    const bool bCategory = Key == TEXT("Category");
    for (const FName &Variable : Variables) {
      if (bCategory || Value.IsEmpty()) {
        FBlueprintEditorUtils::RemoveBlueprintVariableMetaData(Blueprint, Variable, nullptr, Key);
      } else {
        FBlueprintEditorUtils::SetBlueprintVariableMetaData(Blueprint, Variable, nullptr, Key, Value);
      }
      if (bCategory) {
        FBlueprintEditorUtils::SetBlueprintVariableCategory(Blueprint, Variable, nullptr, FText::FromString(Value), true);
      }
    }
    Applied.Add(Key.ToString());
  }
  FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
  return Applied;
}

bool HandleBlueprintSetVariableMetadata(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("set_variable_metadata"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_set_variable_metadata"));
    if (Path.IsEmpty()) {
      return true;
    }

    // variableNames: the same metadata on several variables in one call (five
    // ExposeOnSpawn flags used to be five calls, five compiles, five saves).
    TArray<FString> VarNames = McpReadVariableNames(LocalPayload);
    if (VarNames.Num() == 0) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("variableName or variableNames required"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    const TSharedPtr<FJsonValue> MetaVal =
        LocalPayload->TryGetField(TEXT("metadata"));
    const TSharedPtr<FJsonObject> MetaObjPtr =
        MetaVal.IsValid() && MetaVal->Type == EJson::Object
            ? MetaVal->AsObject()
            : nullptr;
    if (!MetaObjPtr.IsValid()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("metadata object required"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }
    // Replication is a flag of the variable that no metadata sets: the key was written and answered as applied, and the
    // variable still did not replicate.
    for (const auto &Pair : MetaObjPtr->Values) {
      const FString Key(*Pair.Key);
      if (Key.Contains(TEXT("replicat")) || Key.Equals(TEXT("repnotify"), ESearchCase::IgnoreCase)) {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("'%s' is not metadata but a flag of the variable: manage_networking configure_replication sets it (setting "
                                 "property, condition or rep_notify). Nothing was changed."), *Key),
            TEXT("INVALID_ARGUMENT"));
        return true;
      }
    }

    FString Normalized;
    UBlueprint *Blueprint = LoadBlueprintOrReply(Context, Path, Normalized);
    if (!Blueprint) {
      return true;
    }

    const FString RegistryKey = Normalized.IsEmpty() ? Path : Normalized;

    TArray<FString> Missing;
    TArray<FString> Known;
    McpMatchVariableNames(Blueprint, VarNames, Missing, Known);
    TArray<FName> VarFNames;
    for (const FString &Name : VarNames) {
      VarFNames.Add(FName(*Name));
    }

    if (Missing.Num() > 0) {
      TSharedPtr<FJsonObject> Err = McpHandlerUtils::CreateResultObject();
      Err->SetStringField(TEXT("error"), TEXT("Variable not found"));
      const FString Message = FString::Printf(TEXT("Variable not found: %s. The Blueprint's variables: %s."),
          *FString::Join(Missing, TEXT(", ")), Known.Num() > 0 ? *FString::Join(Known, TEXT(", ")) : TEXT("<none>"));
      Bridge.SendAutomationResponse(RequestingSocket, RequestId, false, Message, Err,
                             TEXT("VARIABLE_NOT_FOUND"));
      return true;
    }
    const FString VarName = VarNames[0];

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    TArray<FString> AppliedKeys;
    // One undo step for every key and variable, as add_variable leaves one; closed before the compile and the save.
    {
      FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Set Variable Metadata")),
                                              EMcpMutationDurability::EditorStateOnly, {Blueprint});
      AppliedKeys = McpWriteVariableMetadata(Blueprint, VarFNames, *MetaObjPtr);
      Transaction.DescribeInto(Resp);
    }
    McpSafeCompileBlueprint(Blueprint);
    const bool bSaved = SaveLoadedAssetThrottled(Blueprint);

    const TSharedPtr<FJsonObject> Snapshot =
        FEngineWire_BuildBlueprintSnapshot(Blueprint, RegistryKey);

    Resp->SetStringField(TEXT("blueprintPath"), RegistryKey);
    Resp->SetStringField(TEXT("variableName"), VarName);
    TArray<TSharedPtr<FJsonValue>> VarNamesJson = McpHandlerUtils::ToJsonStringArray(VarNames);
    Resp->SetArrayField(TEXT("variableNames"), VarNamesJson);
    Resp->SetBoolField(TEXT("saved"), bSaved);

    TArray<TSharedPtr<FJsonValue>> AppliedKeysJson = McpHandlerUtils::ToJsonStringArray(AppliedKeys);
    Resp->SetArrayField(TEXT("appliedKeys"), AppliedKeysJson);
    if (Snapshot.IsValid() && Snapshot->HasField(TEXT("metadata"))) {
      Resp->SetObjectField(TEXT("metadata"),
                           Snapshot->GetObjectField(TEXT("metadata")));
    }
    // Without assetPath the receipt listed no change though the Blueprint was modified and saved.
    McpHandlerUtils::AddVerification(Resp, Blueprint);

    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Variable metadata applied"), Resp, FString());

    return true;
  }

  return false;
}
} // namespace McpBlueprintHandlers
