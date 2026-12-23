#include "Domains/Blueprint/McpBPActionContext.h"

#include "Domains/Blueprint/Components/McpBPScsOpFields.h"
#include "Domains/Blueprint/Components/McpBPScsTransform.h"
#include "Domains/SCS/McpSCSParentResolve.h"
#include "Domains/SCS/McpSCSPropagate.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Foundation/BridgeHelpers/Properties/McpComponentLookup.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"

namespace McpBlueprintHandlers {
namespace {
// The template an edit of Name writes, found as the batch's edit finds it (this Blueprint's node, a native part, a parent
// Blueprint's part as this Blueprint has it), with no override made: its values are what placed copies follow.
UActorComponent *ScsReachTemplate(UBlueprint *Blueprint, USimpleConstructionScript *SCS, const FString &Name) {
  USCS_Node *Node = FindScsNodeByName(SCS, Name);
  UActorComponent *Template = Node ? Node->ComponentTemplate : nullptr;
  if (!Template) {
    Template = McpScsParent::FindInheritedComponent(Blueprint, Name);
  }
  if (!Template && Blueprint->GeneratedClass) {
    Template = McpPropertyCdoComponents::FindCdoComponent(Blueprint, Blueprint->GeneratedClass->GetDefaultObject(), Name, false);
  }
  return Template;
}
} // namespace

void CaptureScsOpEdits(McpScsPropagate::FDefaults &Defaults, UActorComponent *Template, const TSharedPtr<FJsonObject> &Op) {
  const TSharedPtr<FJsonObject> *Transform = nullptr;
  if (const USceneComponent *Scene = Cast<USceneComponent>(Template); Scene && Op->TryGetObjectField(TEXT("transform"), Transform) && Transform) {
    if (ExtractVectorField(*Transform, TEXT("location"), Scene->GetRelativeLocation()) != Scene->GetRelativeLocation()) {
      Defaults.Capture(TEXT("RelativeLocation"));
    }
    if (ExtractRotatorField(*Transform, TEXT("rotation"), Scene->GetRelativeRotation()) != Scene->GetRelativeRotation()) {
      Defaults.Capture(TEXT("RelativeRotation"));
    }
    if (ExtractVectorField(*Transform, TEXT("scale"), Scene->GetRelativeScale3D()) != Scene->GetRelativeScale3D()) {
      Defaults.Capture(TEXT("RelativeScale3D"));
    }
  }
  const TSharedPtr<FJsonObject> *Properties = nullptr;
  if (Op->TryGetObjectField(TEXT("properties"), Properties) && Properties) {
    for (const auto &Pair : (*Properties)->Values) {
      if (!Pair.Value.IsValid()) {
        continue;
      }
      const FString Key(*Pair.Key); // 5.8 keys are not FString
      void *Container = nullptr;
      FString Resolved, Error;
      if (McpIsCollisionSetterKey(Template, Key)) {
        Defaults.CaptureCollision();
      } else if (McpResolvePropertyPath(Template, Key, Container, Resolved, Error) && Container) {
        Defaults.Capture(Resolved);
      }
    }
  }
  if (!ScsOpMeshPath(Op).IsEmpty()) {
    Defaults.Capture(TEXT("StaticMesh"));
  }
  if (!ScsOpMaterialPath(Op).IsEmpty()) {
    Defaults.Capture(TEXT("OverrideMaterials"));
  }
}

bool ModifyScsReachesOutside(UBlueprint *LocalBP, USimpleConstructionScript *LocalSCS, const TArray<TSharedPtr<FJsonValue>> &Ops) {
  // Nothing to read for a caller every copy is open to, or when no copy lies outside the caller's paths.
  if (!LocalBP || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted() || !McpPropertyCdoComponents::PlacedOutsideCaller(LocalBP)) {
    return false;
  }
  TSet<FName> Added;                      // names the batch adds: every placed copy has the component then and follows it
  TSet<const UActorComponent *> Edited;   // components it already has that an operation edits, whatever name each used
  for (const TSharedPtr<FJsonValue> &Each : Ops) {
    // Every entry is an object with a type: ValidateModifyScsOperations refused the batch otherwise.
    const TSharedPtr<FJsonObject> Op = MakeShared<FJsonObject>(*Each->AsObject());
    McpScsTransform::FoldDirect(Op); // a location given on the operation itself is an edit too, as the batch applies it
    FString Type, Name;
    Op->TryGetStringField(TEXT("type"), Type);
    Op->TryGetStringField(TEXT("componentName"), Name);
    const FName Key(*Name);
    const bool bAdd = Type.Equals(TEXT("add_component"), ESearchCase::IgnoreCase);
    if (bAdd && !Added.Contains(Key) && !FindScsNodeByName(LocalSCS, Name)) {
      Added.Add(Key);
      if (ScsAddSetsPlacedValues(Op)) {
        return true;
      }
      continue;
    }
    // An add of a component the batch finds edits it as modify does, when it carries something to set.
    if ((!bAdd && !Type.Equals(TEXT("modify_component"), ESearchCase::IgnoreCase)) || !ScsOpHasEdits(Op)) {
      continue;
    }
    UActorComponent *Template = Added.Contains(Key) ? nullptr : ScsReachTemplate(LocalBP, LocalSCS, Name);
    if (!Template && Added.Num() == 0) {
      continue; // the operation fails, changing nothing
    }
    // A name not found once the batch adds something may be the one an add took (a name in use gets a free one beside
    // it): that component is on every placed copy by then, which follows each value set on it. A second edit of one
    // component is followed by whatever copies the first left holding its value, which cannot be read before the first
    // lands. Any placed copy outside counts for either.
    bool bEdited = false;
    if (Template) {
      Edited.Add(Template, &bEdited);
    }
    if (!Template || bEdited) {
      return true;
    }
    McpScsPropagate::FDefaults Defaults{Template, LocalBP, Key};
    CaptureScsOpEdits(Defaults, Template, Op);
    if (McpPropertyCdoComponents::ReachesOutsideCaller(Defaults.Followers())) {
      return true;
    }
  }
  return false;
}
} // namespace McpBlueprintHandlers
