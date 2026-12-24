#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/Components/McpBPScsOpFields.h"
#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Domains/SCS/McpSCSHandlers.h"
#include "Domains/SCS/McpSCSSupport.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Domains/ControlActor/Placement/McpPartPlacement.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpBlueprintHandlers {
// `add_component` used to be answered here by a second, thinner implementation
// that created the SCS node and stopped: it never read parentComponent, meshPath
// or materialPath, ran no verification, and still reported success - so
// attaching to a named parent silently produced an unparented component. Only
// the `add_scs_component` spelling reached FSCSHandlers::AddSCSComponent, which
// does all of it. One implementation now serves both spellings.
bool HandleScsAddComponent(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (!ActionMatchesPattern(TEXT("add_component")) &&
      !ActionMatchesPattern(TEXT("add_scs_component"))) {
    return false;
  }
  TGuardValue<bool> SaveScope(FSCSHandlers::bSaveScsChanges, GetJsonBoolField(Payload, TEXT("save"), true));

  const FString BlueprintPath = ResolveBlueprintRequestedPath();
  const FString ComponentClass = ScsOpComponentClass(Payload);
  const FString ComponentName = GetJsonStringField(Payload, TEXT("componentName"));
  // `attachTo` is the spelling the contract publishes and the one the batch
  // operations[] path reads; this single-add path only ever looked for
  // parentComponent, so an `attachTo: "Mesh"` was dropped on the floor, the
  // parent came out empty, and the node landed on the root -- reported as a
  // success naming CollisionCylinder as the parent.
  const FString ParentName = McpGetFirstStringField(Payload, {TEXT("parentComponent"), TEXT("attachTo")});
  const FString MeshPath = ScsOpMeshPath(Payload);
  const FString MaterialPath = ScsOpMaterialPath(Payload);

  if (ComponentClass.IsEmpty() || ComponentName.IsEmpty()) {
    Bridge.SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("add_component requires componentClass and componentName"),
        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // A transform or properties reach every placed copy: refused before the add when one lies outside the caller's paths.
  // They go on the new component's template, as a mesh or material does, before the one compile, which each copy takes
  // as it is rebuilt; an empty properties object sets nothing.
  FString LoadedPath, LoadError;
  const bool bSetsValues = Payload.IsValid() && ScsAddSetsPlacedValues(Payload);
  if (bSetsValues &&
      McpPropertyCdoComponents::PlacedOutsideCaller(LoadBlueprintAsset(BlueprintPath, LoadedPath, LoadError))) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, McpPropertyCdoComponents::OutsidePlacedCopiesRefusal,
                               McpAuthorizationCodes::PathNotPermitted);
    return true;
  }
  // Compiled and saved after the add and again after each value, a component with a place and four properties took six
  // of both: half a minute for a Blueprint many others read.
  TOptional<FMcpHoldCompiles> Hold;
  Hold.Emplace(bSetsValues);
  TSharedPtr<FJsonObject> Result = FSCSHandlers::AddSCSComponent(
      BlueprintPath, ComponentClass, ComponentName, ParentName, MeshPath, MaterialPath);
  const bool bAdded = GetJsonBoolField(Result, TEXT("success"));

  // The contract publishes location/rotation/scale on this action, but the add
  // path never read them: a muzzle placed at the barrel tip in the same call
  // silently landed at the component origin, so bullets spawned inside the
  // grip. Apply them here rather than making every caller follow up with a
  // second set_transform they have no way to know they need.
  // The values below go on the component this call added: undoing the add takes them back with it.
  TGuardValue<bool> WithinAdd(FMcpScsEditStep::bWithinAdd, true);
  const bool bHasTransform = Payload.IsValid() &&
      (Payload->HasField(TEXT("location")) || Payload->HasField(TEXT("rotation")) ||
       Payload->HasField(TEXT("scale")));
  if (bHasTransform && GetJsonBoolField(Result, TEXT("success"))) {
    const TSharedPtr<FJsonObject> Moved =
        FSCSHandlers::SetSCSComponentTransform(BlueprintPath, ComponentName, Payload);
    // AddSCSComponent snapshotted the node before the move, so reporting its
    // verification here would answer a placed component with location 0,0,0.
    const TSharedPtr<FJsonObject> *Fresh = nullptr;
    if (!GetJsonBoolField(Moved, TEXT("success"))) {
      // The node exists but sits where it was created; answering success here
      // would be the silent misplacement this path was written to end.
      const FString Code = GetJsonStringField(Moved, TEXT("errorCode"));
      Result->SetBoolField(TEXT("success"), false);
      Result->SetStringField(
          TEXT("message"),
          FString::Printf(TEXT("Component '%s' was added but its transform was not applied: %s"),
                          *ComponentName, *GetJsonStringField(Moved, TEXT("error"))));
      Result->SetStringField(TEXT("error"),
                             Code.IsEmpty() ? TEXT("SCS_TRANSFORM_FAILED") : *Code);
    } else if (Moved.IsValid() &&
               Moved->TryGetObjectField(TEXT("scsVerification"), Fresh) && Fresh) {
      Result->SetObjectField(TEXT("scsVerification"), *Fresh);
    }
  }
  // `properties` is published on this action too, and was dropped exactly the
  // way the transform was: a SpringArm added with TargetArmLength 1100 came out
  // at the class default 300 and the call still reported success. Route each
  // one through the same setter the modify path already uses.
  const TSharedPtr<FJsonObject> *PropertiesObj = nullptr;
  if (Payload.IsValid() &&
      Payload->TryGetObjectField(TEXT("properties"), PropertiesObj) &&
      PropertiesObj != nullptr && GetJsonBoolField(Result, TEXT("success"))) {
    TArray<FString> Rejected;
    // The names that took their value, so the reply says what it set without a read-back.
    TArray<TSharedPtr<FJsonValue>> AppliedNames;
    TSharedPtr<FJsonObject> LatestVerification;
    // Iterate Values directly: UE 5.8 keys the map by UE::FSharedString and 5.7
    // by FString, but *Pair.Key is const TCHAR* on both.
    for (const auto &Pair : (*PropertiesObj)->Values) {
      const FString PropName(*Pair.Key);
      const TSharedPtr<FJsonObject> Applied = FSCSHandlers::SetSCSComponentProperty(
          BlueprintPath, ComponentName, PropName, Pair.Value);
      if (!GetJsonBoolField(Applied, TEXT("success"))) {
        Rejected.Add(FString::Printf(TEXT("%s (%s)"), *PropName, *GetJsonStringField(Applied, TEXT("error"))));
        continue;
      }
      AppliedNames.Add(MakeShared<FJsonValueString>(PropName));
      // Same snapshot problem the transform path already solves: AddSCSComponent
      // built its verification before these properties existed, so a component
      // given RelativeScale3D here answers scale 1,1,1 and reads as a property
      // that did not apply. Carry the newest snapshot forward instead.
      const TSharedPtr<FJsonObject> *Fresh = nullptr;
      if (Applied.IsValid() &&
          Applied->TryGetObjectField(TEXT("scsVerification"), Fresh) && Fresh) {
        LatestVerification = *Fresh;
      }
    }
    if (LatestVerification.IsValid()) {
      Result->SetObjectField(TEXT("scsVerification"), LatestVerification);
    }
    Result->SetArrayField(TEXT("appliedProperties"), AppliedNames);
    if (Rejected.Num() > 0) {
      // The component exists but is not configured the way the caller asked.
      // Reporting success here is the silent default-value bug this path was
      // written to end.
      // The sentence is the error, which SendScsResult answers with: it stood in message, and the caller heard the code alone.
      const FString Why = FString::Printf(TEXT("Component '%s' was added, but these properties did not apply: %s"),
                                          *ComponentName, *FString::Join(Rejected, TEXT("; ")));
      McpSCSHandlers::SCSFail(Result, Why, TEXT("SCS_PROPERTY_FAILED"));
      Result->SetStringField(TEXT("message"), Why);
    }
  }
  Hold.Reset();
  if (UBlueprint *Blueprint = bSetsValues && bAdded ? LoadBlueprintAsset(BlueprintPath, LoadedPath, LoadError) : nullptr) {
    bool bCompiled = false, bSaved = false;
    FSCSHandlers::FinalizeBlueprintSCSChange(Blueprint, bCompiled, bSaved);
    Result->SetBoolField(TEXT("compiled"), bCompiled);
    Result->SetBoolField(TEXT("saved"), bSaved);
  }
  // A part added inside another part, or below the actor's capsule, is named in the reply.
  if (GetJsonBoolField(Result, TEXT("success"))) {
    McpPartPlacement::AppendPartWarnings(BlueprintPath, {ComponentName}, Result);
  }
  SendScsResult(Context, Result);
  return true;
}
}
