#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Domains/SCS/McpSCSHandlers.h"
#include "Domains/SCS/McpSCSSupport.h"
#include "Domains/SCS/McpSCSPropagate.h"
#include "Foundation/McpCapabilityAuthorization.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "Components/SceneComponent.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"

TSharedPtr<FJsonObject> FSCSHandlers::SetSCSComponentTransform(
    const FString &BlueprintPath, const FString &ComponentName,
    const TSharedPtr<FJsonObject> &TransformData) {
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();

  UBlueprint *Blueprint = McpSCSHandlers::LoadScsBlueprint(BlueprintPath, Result);
  if (!Blueprint) {
    return Result;
  }

  // Resolve through the same shared resolver set_scs_property uses. Scanning only
  // this Blueprint's own SCS missed every inherited component — including the
  // native Mesh a Character Blueprint gets from ACharacter — so set_transform
  // answered SCS_COMPONENT_TEMPLATE_NOT_FOUND for a component set_property had
  // just written to a moment earlier.
  UObject *CDO = Blueprint->GeneratedClass
                     ? Blueprint->GeneratedClass->GetDefaultObject()
                     : nullptr;
  bool bFoundComponent = false;
  const bool bWasDirty = Blueprint->GetOutermost()->IsDirty();
  // One undo step from here (an inherited component's override is made as the template is found) to the compile; a
  // return before the compile leaves none.
  FMcpScsEditStep Step(TEXT("Set Component Transform"));
  McpPropertyCdoComponents::FCreatedInheritedOverride CreatedOverride;
  UObject *ComponentTemplate = McpPropertyCdoComponents::FindCdoComponent(
      Blueprint, CDO, ComponentName, /*bCreateInheritedOverride=*/true,
      &CreatedOverride,
      &bFoundComponent);

  if (!ComponentTemplate) {
    return McpSCSHandlers::SCSFail(Result, bFoundComponent ? FString::Printf( TEXT("Component '%s' is inherited and cannot be overridden on " "this Blueprint. Set the transform on the owning parent " "Blueprint instead."), *ComponentName) : FString::Printf(TEXT("Component or template not found: %s"), *ComponentName), TEXT("SCS_COMPONENT_TEMPLATE_NOT_FOUND"));
  }

  USceneComponent *SceneComp = Cast<USceneComponent>(ComponentTemplate);
  if (!SceneComp) {
    // Undo the override the resolver may have just created, so a component that
    // has no transform does not leave a stray ICH entry behind.
    CreatedOverride.Rollback();
    return McpSCSHandlers::SCSFail(Result, TEXT("Component is not a SceneComponent (no transform)"), TEXT("SCS_NOT_SCENE_COMPONENT"));
  }

  // Read-modify-write: start from the template's CURRENT values so a partial
  // payload (e.g. location only) does not stomp rotation/scale back to defaults.
  const FVector CurrentLocation = SceneComp->GetRelativeLocation();
  const FRotator CurrentRotation = SceneComp->GetRelativeRotation();
  const FVector CurrentScale = SceneComp->GetRelativeScale3D();
  double Location[3] = {CurrentLocation.X, CurrentLocation.Y, CurrentLocation.Z};
  double Rotation[3] = {CurrentRotation.Pitch, CurrentRotation.Yaw, CurrentRotation.Roll};
  double Scale[3] = {CurrentScale.X, CurrentScale.Y, CurrentScale.Z};
  const bool bHasLocation = ReadJsonTriple(TransformData->TryGetField(TEXT("location")), {TEXT("x"), TEXT("y"), TEXT("z")}, Location);
  const bool bHasRotation = ReadJsonTriple(TransformData->TryGetField(TEXT("rotation")), {TEXT("pitch"), TEXT("yaw"), TEXT("roll")}, Rotation);
  const bool bHasScale = ReadJsonTriple(TransformData->TryGetField(TEXT("scale")), {TEXT("x"), TEXT("y"), TEXT("z")}, Scale);

  // Writing engine defaults because the caller's fields never arrived is the
  // silent no-op this handler was bitten by — refuse loudly instead.
  if (!bHasLocation && !bHasRotation && !bHasScale) {
    // The override the resolver may have made goes too: it stayed, and the child stopped following the parent.
    CreatedOverride.Rollback();
    return McpSCSHandlers::SCSFail(Result, TEXT("No transform fields provided — pass at least one of location/" "rotation/scale as a [x,y,z] array (or {x,y,z}/{pitch,yaw,roll} object)."), TEXT("INVALID_ARGUMENT"));
  }

  const FTransform NewTransform(FRotator(Rotation[0], Rotation[1], Rotation[2]),
                                FVector(Location[0], Location[1], Location[2]),
                                FVector(Scale[0], Scale[1], Scale[2]));
  // Only the fields this call changes are written and followed (within the tolerance a component's own setters keep):
  // a placed copy following an unchanged one takes nothing from the call, so it does not decide whether the call runs.
  const bool bMoves = !NewTransform.GetLocation().Equals(CurrentLocation, 1.e-4f);
  const bool bTurns = !FRotator(Rotation[0], Rotation[1], Rotation[2]).Equals(CurrentRotation, 1.e-4f);
  const bool bScales = NewTransform.GetScale3D() != CurrentScale;
  if (!bMoves && !bTurns && !bScales) {
    // It stands there already. No override is left, so an inherited component goes on following its parent, and nothing
    // compiles; changes the Blueprint had before are saved, as the call asks.
    CreatedOverride.Rollback();
    Blueprint->GetOutermost()->SetDirtyFlag(bWasDirty);
    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Component '%s' has that transform already: nothing was changed."), *ComponentName));
    Result->SetBoolField(TEXT("compiled"), false);
    Result->SetBoolField(TEXT("saved"), bSaveScsChanges && McpCompileHolds() == 0 && (!bWasDirty || McpSafeAssetSave(Blueprint)));
    McpHandlerUtils::AddVerification(Result, Blueprint);
    return Result;
  }

  {
    // Placed actors keep their old component values across the recompile unless
    // the change is pushed to them the way the Blueprint editor does: a transform
    // fix to BP_DeployTower reached the template and no tower in any level. An
    // instance someone moved by hand keeps its own value.
    McpScsPropagate::FDefaults Defaults{SceneComp, Blueprint, FName(*ComponentName)};
    if (bMoves) { Defaults.Capture(TEXT("RelativeLocation")); }
    if (bTurns) { Defaults.Capture(TEXT("RelativeRotation")); }
    if (bScales) { Defaults.Capture(TEXT("RelativeScale3D")); }
    if (McpPropertyCdoComponents::ReachesOutsideCaller(Defaults.Followers())) {
      CreatedOverride.Rollback();
      return McpSCSHandlers::SCSFail(Result, McpPropertyCdoComponents::OutsidePlacedCopiesRefusal, McpAuthorizationCodes::PathNotPermitted);
    }
    Step.Record(SceneComp);
    // The setters move by the difference from the template's cached world transform, which nothing refreshes when
    // the relative values are written under it (an undo, a plain property write): asked for the value the cache
    // still held, they moved nothing, and the call answered "Transform did not stick". Brought up to date first.
    SceneComp->UpdateComponentToWorld();
    // Each changed field by its own setter, which leaves the others exactly as they were (a whole transform rebuilt the
    // rotation from a quaternion, so an unchanged one could come back a hair off and no longer match its copies).
    if (bMoves) { SceneComp->SetRelativeLocation(NewTransform.GetLocation()); }
    if (bTurns) { SceneComp->SetRelativeRotation(FRotator(Rotation[0], Rotation[1], Rotation[2])); }
    if (bScales) { SceneComp->SetRelativeScale3D(NewTransform.GetScale3D()); }
    bool bCompiled = false;
    bool bSaved = false;
    FinalizeTemplateEdit(Blueprint, Defaults, Step, Result, bCompiled, bSaved);

    // An inherited or native component has no SCS node of its own: the template is found again through the
    // resolver after the compile, as set_property does (the one written before it, for a native part the previous
    // class default's component, proves nothing), and node verification is attached when there is a node.
    USimpleConstructionScript *SCS = Blueprint->SimpleConstructionScript;
    USCS_Node *VerifiedNode = FindScsNodeByName(SCS, ComponentName);
    USceneComponent *VerifiedSceneComp = Cast<USceneComponent>(McpPropertyCdoComponents::FindCdoComponent(
        Blueprint, Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr,
        ComponentName, /*bCreateInheritedOverride=*/false));
    if (!VerifiedSceneComp ||
        !VerifiedSceneComp->GetRelativeTransform().Equals(NewTransform)) {
      McpSCSHandlers::SCSFail(Result,
              FString::Printf(TEXT("Verification failed: Transform did not stick for component '%s'"), *ComponentName),
              TEXT("SCS_TRANSFORM_VERIFICATION_FAILED"));
      Result->SetBoolField(TEXT("compiled"), bCompiled);
      Result->SetBoolField(TEXT("saved"), bSaved);
      if (VerifiedNode) {
        McpSCSHandlers::AddSCSNodeVerification(Result, SCS, VerifiedNode);
      }
      return Result;
    }

    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(
        TEXT("message"),
        FString::Printf(TEXT("Transform set for component '%s'"),
                        *ComponentName));
    Result->SetBoolField(TEXT("compiled"), bCompiled);
    Result->SetBoolField(TEXT("saved"), bSaved);
    if (VerifiedNode) {
      McpSCSHandlers::AddSCSNodeVerification(Result, SCS, VerifiedNode);
    }
    McpHandlerUtils::AddVerification(Result, Blueprint);
  }

  return Result;
}
