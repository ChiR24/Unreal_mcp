#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Domains/Blueprint/Components/McpBPScsOpFields.h"
#include "Domains/Blueprint/Components/McpBPScsTemplateAssets.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "Domains/SCS/McpSCSHandlers.h"
#include "Domains/SCS/McpSCSParentResolve.h"
#include "Domains/SCS/McpSCSPropagate.h"
#include "Domains/Blueprint/Components/McpBPScsPropBag.h"
#include "Domains/Blueprint/Components/McpBPScsTransform.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Components/ActorComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "SubobjectDataSubsystem.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintHandlers {
namespace {
// The mesh and material an add set on its new template before the compile that added it: whether either landed, and
// what did not ("part: reason").
struct FScsAssetsSetBefore {
  bool bApplied = false;
  TArray<FString> Misses;
};

// Before: the add already set Op's mesh and material on the template, so they are reported here and neither written
// nor pushed to placed copies again.
void ApplyModifyScsModifyComponent(UBlueprint *LocalBP, USimpleConstructionScript *LocalSCS, const TSharedPtr<FJsonObject> &Op,
                                   TSharedPtr<FJsonObject> OpSummary, const FScsAssetsSetBefore *Before = nullptr) {
FString ComponentName;
Op->TryGetStringField(TEXT("componentName"), ComponentName);
const TSharedPtr<FJsonValue> PropertiesVal = Op->TryGetField(TEXT("properties"));
const TSharedPtr<FJsonObject> PropertiesObj = PropertiesVal.IsValid() && PropertiesVal->Type == EJson::Object ? PropertiesVal->AsObject() : nullptr;
if (ComponentName.IsEmpty()) {
  OpSummary->SetBoolField(TEXT("success"), false);
  OpSummary->SetStringField(
      TEXT("warning"), TEXT("Missing component name"));
  return;
}
USCS_Node *Node = FindScsNodeByName(LocalSCS, ComponentName);
// An inherited native component (ACharacter's Mesh, CapsuleComponent, ...) has
// no USCS_Node, so the SCS-only lookup reported "Component not found" for a
// component the Blueprint plainly has. set_scs_property has resolved those
// through the CDO for a while; the batch path had not.
UActorComponent *Template = Node ? Node->ComponentTemplate : nullptr;
if (!Template) { Template = McpScsParent::FindInheritedComponent(LocalBP, ComponentName); }
// A parent Blueprint's component is edited through this Blueprint's override of it, as the Details panel does: get_scs
// listed it as inherited while every edit here called it unknown. An override nothing landed on is undone below.
McpPropertyCdoComponents::FCreatedInheritedOverride Created;
if (!Template && LocalBP && LocalBP->GeneratedClass) {
  Template = McpPropertyCdoComponents::FindCdoComponent(LocalBP, LocalBP->GeneratedClass->GetDefaultObject(), ComponentName, true, &Created);
}
if (!Template) {
  OpSummary->SetBoolField(TEXT("success"), false);
  OpSummary->SetStringField(TEXT("warning"), FString::Printf(
      TEXT("'%s' is neither a component of this Blueprint nor one it inherits; call get_scs to list what it has."), *ComponentName));
  return;
}
bool bAnySuccess = false;
FMcpScsEditStep::Record(Template);
McpScsPropagate::FDefaults Defaults{Template, LocalBP, FName(*ComponentName)};
// Every old value is read before the first write: two writes to one value (a location and RelativeLocation) change it
// once for the copies, and what is refused here is what the writes would reach.
CaptureScsOpEdits(Defaults, Template, Op);
if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted() && McpPropertyCdoComponents::ReachesOutsideCaller(Defaults.Followers())) {
  Created.Rollback();
  OpSummary->SetBoolField(TEXT("success"), false);
  OpSummary->SetStringField(TEXT("warning"), McpPropertyCdoComponents::OutsidePlacedCopiesRefusal);
  return;
}
// Read as well, so that an edit which leaves a component as it was still answers how many copies it changed (0).
for (const TCHAR *Path : {TEXT("RelativeLocation"), TEXT("RelativeRotation"), TEXT("RelativeScale3D"), TEXT("StaticMesh"), TEXT("OverrideMaterials")}) {
  Defaults.Capture(Path);
}
// What did not land - transform parts, properties, mesh and material alike - is named in the batch's warnings.
TArray<FString> Rejected = McpScsTransform::Apply(Template, Op, bAnySuccess);
if (PropertiesObj.IsValid()) {
  const TArray<FString> Refused = McpScsPropertyBag::Apply(Template, PropertiesObj, bAnySuccess);
  // The names that took their value ("Name: reason" is how a refused one reads), as add_scs_component answers them.
  TArray<FString> Applied;
  for (const auto &Pair : PropertiesObj->Values) {
    const FString Key(*Pair.Key); // 5.8 keys are not FString
    if (!Refused.ContainsByPredicate([&Key](const FString &Each) { return Each.StartsWith(Key + TEXT(":")); })) {
      Applied.Add(Key);
    }
  }
  OpSummary->SetArrayField(TEXT("appliedProperties"), McpHandlerUtils::ToJsonStringArray(Applied));
  Rejected.Append(Refused);
}
bool bAssetsApplied = Before && Before->bApplied;
if (Before) {
  Rejected.Append(Before->Misses);
} else {
  Rejected.Append(ApplyScsTemplateAssets(Template, Op, bAssetsApplied));
}
bAnySuccess = bAssetsApplied || bAnySuccess;
if (Rejected.Num() > 0) {
  TArray<TSharedPtr<FJsonValue>> Values = McpHandlerUtils::ToJsonStringArray(Rejected);
  OpSummary->SetArrayField(TEXT("rejectedProperties"), Values);
}
// A mesh or material given to an instanced component: its materials get the instanced mesh usage, saved.
if (bAnySuccess && Template->IsA<UInstancedStaticMeshComponent>()) { McpMaterialUsage::EnsureForBlueprintInstances(LocalBP, true, *OpSummary); }
// Not to one who hides it in the same step: 52 of 83 such hints told a caller what it had just done.
const bool bHides = PropertiesObj.IsValid() && (PropertiesObj->HasField(TEXT("bVisible")) || PropertiesObj->HasField(TEXT("bHiddenInGame")));
const FString HiddenHint = bAssetsApplied && !bHides ? McpScsHiddenHint(Template, ComponentName) : FString();
if (!HiddenHint.IsEmpty()) { OpSummary->SetStringField(TEXT("hint"), HiddenHint); }
McpScsPropagate::PropagateAndReport(Defaults, OpSummary);
McpScsPropagate::Pending().Emplace(Template, Defaults);
OpSummary->SetBoolField(TEXT("success"), bAnySuccess);
OpSummary->SetStringField(TEXT("componentName"), ComponentName);
if (!bAnySuccess) {
  Created.Rollback();
  OpSummary->SetStringField(TEXT("warning"), TEXT("No transform, properties, mesh or material applied"));
}
}

void ApplyModifyScsAddComponent(UBlueprint *LocalBP, USimpleConstructionScript *LocalSCS, const TSharedPtr<FJsonObject> &Op, TSharedPtr<FJsonObject> OpSummary) {
FString ComponentName;
Op->TryGetStringField(TEXT("componentName"), ComponentName);
const FString ComponentClassPath = ScsOpComponentClass(Op);
FString AttachToName;
Op->TryGetStringField(TEXT("attachTo"), AttachToName);
// UE 5.7 FIX: Use ResolveClassByName to handle short class names like "StaticMeshComponent"
// FSoftClassPath triggers ensure failure when given short package names in UE 5.7+
// ResolveClassByName handles short name resolution via prefix guessing and TObjectIterator
UClass *ComponentClass = ResolveClassByName(ComponentClassPath);

// Fallback: Only use FSoftClassPath if it looks like a full path (contains /)
if (!ComponentClass && ComponentClassPath.Contains(TEXT("/"))) {
  FSoftClassPath ComponentClassSoftPath(ComponentClassPath);
  ComponentClass = ComponentClassSoftPath.TryLoadClass<UActorComponent>();
}
if (!ComponentClass) {
  OpSummary->SetBoolField(TEXT("success"), false);
  OpSummary->SetStringField(TEXT("warning"), ComponentClassPath.IsEmpty()
      ? FString(TEXT("add_component needs a componentClass (or componentType)"))
      : FString::Printf(TEXT("Component class not found: '%s'"), *ComponentClassPath));
// The test the single add makes, before either way of adding: the fallback below is a check() for a class that is
// no component, which took the editor down for componentClass "Actor".
} else if (const FString ClassRefusal = McpScsComponentClassRefusal(ComponentClass, ComponentClassPath); !ClassRefusal.IsEmpty()) {
  OpSummary->SetBoolField(TEXT("success"), false);
  OpSummary->SetStringField(TEXT("warning"), ClassRefusal);
} else {
  USCS_Node *ExistingNode = FindScsNodeByName(LocalSCS, ComponentName);
  if (ExistingNode) {
    OpSummary->SetBoolField(TEXT("success"), true);
    OpSummary->SetStringField(TEXT("componentName"), ComponentName);
    OpSummary->SetStringField(TEXT("warning"),
                              TEXT("Component already exists"));
    // Re-running a prefab definition is how a caller corrects one, so an
    // existing node takes this call's transform, properties, mesh and material
    // instead of being skipped outright.
    if (ScsOpHasEdits(Op)) {
      ApplyModifyScsModifyComponent(LocalBP, LocalSCS, Op, OpSummary);
    }
  } else {
    bool bAddedViaSubsystem = false;
    bool bAssetsSetBefore = false;
    FScsAssetsSetBefore AssetsBefore;
    USubobjectDataSubsystem *Subsystem = nullptr;
    if (GEngine)
      Subsystem =
          GEngine->GetEngineSubsystem<USubobjectDataSubsystem>();
    if (Subsystem) {
      TArray<FSubobjectDataHandle> ExistingHandles;
      Subsystem->K2_GatherSubobjectDataForBlueprint(LocalBP,
                                                    ExistingHandles);
      // Added under the first handle, the root: a subobject handle carries no name to pick another parent by, so
      // the attach below moves the new component under the parent the operation names.
      FAddNewSubobjectParams Params;
      Params.ParentHandle = ExistingHandles.Num() > 0 ? ExistingHandles[0] : FSubobjectDataHandle();
      Params.NewClass = ComponentClass;
      Params.BlueprintContext = LocalBP;
      FText FailReason;
      const FSubobjectDataHandle NewHandle = Subsystem->AddNewSubobject(Params, FailReason);
      if (NewHandle.IsValid()) {
        // A member of that name, or of the name with the _GEN_VARIABLE suffix, takes the first free <name>_<n>.
        // Free: no member of it or of it with _GEN_VARIABLE on the class, and nothing the Blueprint's own name check
        // refuses (a variable, a component node, a function). Past 999 the engine's own unique-name search decides.
        const UClass *Class = LocalBP->GeneratedClass;
        const auto Free = [&](const FString &Name) {
          return !(Class && (Class->FindPropertyByName(FName(*Name)) || Class->FindPropertyByName(FName(*(Name + TEXT("_GEN_VARIABLE")))))) &&
                 FKismetNameValidator(LocalBP).IsValid(FName(*Name)) == EValidatorResult::Ok;
        };
        FString UniqueName = ComponentName;
        for (int32 Suffix = 1; !Free(UniqueName); ++Suffix) {
          UniqueName = Suffix < 1000 ? FString::Printf(TEXT("%s_%d"), *ComponentName, Suffix)
                                     : FBlueprintEditorUtils::FindUniqueKismetName(LocalBP, ComponentName).ToString();
          if (Suffix >= 1000) {
            break;
          }
        }
        const FName TargetVarName = FName(*UniqueName);
        if (UniqueName != ComponentName) {
          OpSummary->SetStringField(TEXT("originalName"), ComponentName);
          OpSummary->SetStringField(TEXT("renamedTo"), UniqueName);
        }
        Subsystem->RenameSubobjectMemberVariable(LocalBP, NewHandle, TargetVarName);
        // A mesh or material goes on the new template before the compile, as add_scs_component sets them: every placed
        // copy takes them as it is rebuilt, and none is written to a copy afterwards (ScsAddSetsPlacedValues).
        if (const USCS_Node *Added = FindScsNodeByName(LocalBP->SimpleConstructionScript, UniqueName)) {
          AssetsBefore.Misses = ApplyScsTemplateAssets(Added->ComponentTemplate, Op, AssetsBefore.bApplied);
          bAssetsSetBefore = true;
        }
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(LocalBP);
        // Compiled for the operations after it; saving is the batch's own step (save, applyAndSave): a save here
        // wrote the Blueprint to disk under save:false while the reply said saved:false. A compile must not run inside
        // the batch's undo step: the step so far ends here and the next begins after it.
        // One that another add follows leaves the compile to that (McpBPModifyScs.cpp).
        if (McpCompileHolds() == 0) {
          FMcpScsBatchStep::End();
          McpSafeCompileBlueprint(LocalBP);
          FMcpScsBatchStep::Begin(LocalBP);
        }
        bAddedViaSubsystem = true;
      }
    }
    if (bAddedViaSubsystem) {
      OpSummary->SetBoolField(TEXT("success"), true);
      OpSummary->SetStringField(TEXT("componentName"), ComponentName);
      // The node was added under the root: attach it by the name it got now that it exists, and report it. Looked
      // up by the name asked for, a renamed node was never found and stayed on the root.
      FString AddedName = ComponentName;
      OpSummary->TryGetStringField(TEXT("renamedTo"), AddedName);
      McpScsParent::AttachAndReport(LocalBP, LocalBP->SimpleConstructionScript,
                                    AddedName, AttachToName, OpSummary);
      const FString AttachFailure = OpSummary->GetBoolField(TEXT("success")) ? FString() : OpSummary->GetStringField(TEXT("warning"));
      if (AttachToName.TrimStartAndEnd().IsEmpty()) {
        McpScsParent::ReportParent(LocalBP->SimpleConstructionScript, AddedName, OpSummary);
      }
      // The contract says add_component also takes `transform`, a `properties`
      // bag, `meshPath` and `materialPath`, but this only ever created the node:
      // in a batch every placement and every mesh assignment was accepted,
      // reported success, and silently dropped, so a prefab built this way came
      // out as a pile of empty components at the origin. Reuse the modify path
      // on the node just added, whichever of them the operation names.
      if (ScsOpHasEdits(Op)) {
        const TSharedPtr<FJsonObject> Applied = bAssetsSetBefore ? ScsOpWithoutAssets(Op) : MakeShared<FJsonObject>(*Op);
        Applied->SetStringField(TEXT("componentName"), AddedName);
        ApplyModifyScsModifyComponent(LocalBP, LocalBP->SimpleConstructionScript, Applied, OpSummary,
                                      bAssetsSetBefore ? &AssetsBefore : nullptr);
      }
      // The edits after a failed attach answered success over it: a part left on the root read as placed.
      if (!AttachFailure.IsEmpty()) {
        OpSummary->SetBoolField(TEXT("success"), false);
        OpSummary->SetStringField(TEXT("warning"), AttachFailure);
      }
    } else {
      USCS_Node *NewNode =
          LocalSCS->CreateNode(ComponentClass, *ComponentName);
      if (NewNode) {
        LocalSCS->AddNode(NewNode);
        OpSummary->SetBoolField(TEXT("success"), true);
        OpSummary->SetStringField(TEXT("componentName"), ComponentName);
        McpScsParent::AttachAndReport(LocalBP, LocalSCS, ComponentName,
                                      AttachToName, OpSummary);
        const FString AttachFailure = OpSummary->GetBoolField(TEXT("success")) ? FString() : OpSummary->GetStringField(TEXT("warning"));
        if (AttachToName.TrimStartAndEnd().IsEmpty()) {
          McpScsParent::ReportParent(LocalSCS, ComponentName, OpSummary);
        }
        // The subsystem route above places and configures what it added; this one dropped both.
        if (ScsOpHasEdits(Op)) {
          ApplyModifyScsModifyComponent(LocalBP, LocalSCS, Op, OpSummary);
        }
        if (!AttachFailure.IsEmpty()) {
          OpSummary->SetBoolField(TEXT("success"), false);
          OpSummary->SetStringField(TEXT("warning"), AttachFailure);
        }
      } else {
        OpSummary->SetBoolField(TEXT("success"), false);
        OpSummary->SetStringField(TEXT("warning"),
                                  TEXT("Failed to create SCS node"));
      }
    }
  }
}
}
} // namespace

void ApplyModifyScsComponentOperation(UBlueprint *LocalBP, USimpleConstructionScript *LocalSCS, const FString &NormalizedType, const TSharedPtr<FJsonObject> &Op, TSharedPtr<FJsonObject> OpSummary) {
  // location/rotation/scale on the operation itself take the road `transform` takes, for add and modify alike.
  McpScsTransform::FoldDirect(Op);
  if (NormalizedType == TEXT("modify_component")) {
    ApplyModifyScsModifyComponent(LocalBP, LocalSCS, Op, OpSummary);
  } else if (NormalizedType == TEXT("add_component")) {
    ApplyModifyScsAddComponent(LocalBP, LocalSCS, Op, OpSummary);
  }
}
} // namespace McpBlueprintHandlers
