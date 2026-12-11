#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Inventory/McpInventoryShared.h"

bool HandleInventoryReplicationActions(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
  if (SubAction == TEXT("set_inventory_replication")) {
    FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    bool bReplicated = GetJsonBoolField(Payload, TEXT("replicated"), false);
    FString ReplicationCondition = GetJsonStringField(Payload, TEXT("replicationCondition"), TEXT("None"));

    UBlueprint* Blueprint = LoadInventoryBlueprintOrError(
        Bridge, RequestId, RequestingSocket, BlueprintPath);
    if (!Blueprint) {
      return true;
    }

    // Resolve the condition up front: an unknown name used to replicate unconditionally (COND_None)
    // while the caller's value was echoed back as applied. "OwnerOnly" or "COND_OwnerOnly" both name it.
    const FString ConditionName = ReplicationCondition.StartsWith(TEXT("COND_")) ? ReplicationCondition : TEXT("COND_") + ReplicationCondition;
    const int64 Condition = StaticEnum<ELifetimeCondition>()->GetValueByNameString(ConditionName);
    if (Condition == INDEX_NONE) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("Unknown replicationCondition '%s'; use an ELifetimeCondition name such as None, OwnerOnly, SkipOwner, SimulatedOnly or InitialOnly."), *ReplicationCondition),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }

    TArray<FString> ReplicatedVariables;

    TArray<FName> InventoryVarNames = {
      TEXT("InventorySlots"),
      TEXT("MaxSlots"),
      TEXT("CurrentWeight"),
      TEXT("MaxWeight")
    };

    // One step for the flags, closed before the structural compile: Modify() records only into an open transaction,
    // and a request opens none. With none of the variables it stays empty and is dropped.
    FMcpOwnTransaction Step(FText::FromString(TEXT("Configure Inventory Replication")));
    for (FBPVariableDescription& Var : Blueprint->NewVariables) {
      if (InventoryVarNames.Contains(Var.VarName)) {
        // NewVariables lives on the Blueprint: Modify() it before the first flag change so the edit has an undo
        // entry and a change-journal record (repeat calls in one transaction are free).
        Blueprint->Modify();
        if (bReplicated) {
          // Only the replication flag and condition change: a RepNotify function already on the variable is
          // kept (this used to reset it to none, silently dropping the OnRep_ hook the caller had wired).
          Var.PropertyFlags |= CPF_Net;
          Var.ReplicationCondition = static_cast<ELifetimeCondition>(Condition);
        } else {
          Var.PropertyFlags &= ~CPF_Net;
          Var.ReplicationCondition = COND_None;
        }
        ReplicatedVariables.Add(Var.VarName.ToString());
      }
    }
    Step.Keep();

    // Nothing to change used to answer success with modifiedVariables:[].
    if (ReplicatedVariables.Num() == 0) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
          TEXT("The Blueprint has none of the inventory variables this action replicates (InventorySlots, MaxSlots, CurrentWeight, MaxWeight); add them first with manage_blueprint add_variable."),
          TEXT("NOT_FOUND"));
      return true;
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);

    const bool bSaved = GetJsonBoolField(Payload, TEXT("save"), true) && McpSafeAssetSave(Blueprint);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("saved"), bSaved);
    Result->SetBoolField(TEXT("replicated"), bReplicated);
    Result->SetStringField(TEXT("replicationCondition"), ReplicationCondition);
    Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);

    TArray<TSharedPtr<FJsonValue>> VarsArr = McpHandlerUtils::ToJsonStringArray(ReplicatedVariables);
    Result->SetArrayField(TEXT("modifiedVariables"), VarsArr);

    McpHandlerUtils::AddVerification(Result, Blueprint);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Inventory replication configured"), Result);
    return true;
  }

  return false;
}
