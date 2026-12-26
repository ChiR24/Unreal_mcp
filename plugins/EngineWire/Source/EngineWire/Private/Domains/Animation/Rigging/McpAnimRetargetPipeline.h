#pragma once

// Real IK-Rig retargeting. Assigning a target skeleton to a duplicated
// AnimSequence is not a retarget: the tracks keep their source bone names, so
// a Mixamo take dropped onto the UE5 mannequin resolves nothing and plays as
// the bind pose while the call reports success. These helpers build the two
// IK Rigs and the retargeter UE actually needs, then bake through them.

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Safety/McpSafeOperations.h"

#include "Animation/Skeleton.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

// Gated on the NEWEST requirement, not the oldest header. IKRigController.h has
// shipped since 5.0, but the static GetController and SetIKRig(enum) arrived in
// 5.2, the auto-characterizer in 5.4 and CreateNewIKRigAsset in 5.6 (see
// MCP_HAS_IKRIG_CREATE_NEW_ASSET), so a 5.1-5.5 build compiled this and failed.
#if __has_include("RigEditor/IKRigController.h") && \
    __has_include("RigEditor/IKRigAutoCharacterizer.h") && \
    MCP_HAS_IKRIG_CREATE_NEW_ASSET
#define MCP_HAS_IKRIG_PIPELINE 1
#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Rig/IKRigDefinition.h"
#include "RigEditor/IKRigAutoCharacterizer.h"
#include "RigEditor/IKRigController.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "RigEditor/IKRigDefinitionFactory.h"
#else
#define MCP_HAS_IKRIG_PIPELINE 0
#endif

#if MCP_HAS_IKRIG_PIPELINE

// An IK Rig is built from a mesh, not a skeleton: the retarget needs the
// reference pose and the limb proportions, and a USkeleton carries neither.
inline USkeletalMesh *McpFindMeshForSkeleton(USkeleton *Skeleton) {
  if (Skeleton == nullptr) {
    return nullptr;
  }
  if (USkeletalMesh *Preview = Skeleton->GetPreviewMesh()) {
    return Preview;
  }
  IAssetRegistry &Registry =
      FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry")
          .Get();
  // Let the registry do the matching. The Skeleton tag is stored either as the
  // plain object path or as export text (Class'/Path'), so both spellings are
  // asked for; the exact compare below then rules out a skeleton whose name
  // merely prefixes another (SK_Manny vs SK_Manny2), which a substring test
  // used to accept. The unfiltered scan is kept only as a fallback for a tag
  // format neither spelling matches.
  const FSoftObjectPath WantedSkeleton(Skeleton);
  const FName SkeletonTag(TEXT("Skeleton"));
  FARFilter Filter;
  MCP_AR_FILTER_ADD_CLASS(Filter, USkeletalMesh::StaticClass());
  Filter.bRecursivePaths = true;
  Filter.TagsAndValues.Add(SkeletonTag, WantedSkeleton.ToString());
  Filter.TagsAndValues.Add(SkeletonTag, FObjectPropertyBase::GetExportPath(Skeleton));
  TArray<FAssetData> Meshes;
  Registry.GetAssets(Filter, Meshes);
  if (Meshes.Num() == 0) {
    Filter.TagsAndValues.Empty();
    Registry.GetAssets(Filter, Meshes);
  }
  for (const FAssetData &Mesh : Meshes) {
    const FString Tag = Mesh.GetTagValueRef<FString>(SkeletonTag);
    if (!Tag.IsEmpty() && FSoftObjectPath(Tag) == WantedSkeleton) {
      return Cast<USkeletalMesh>(Mesh.GetAsset());
    }
  }
  return nullptr;
}

// Auto-characterization is what makes this usable without a human: it matches
// the hierarchy against UE's shipped templates (UE5 mannequin, Mixamo, Daz and
// friends) and lays in the retarget chains and root that a person would
// otherwise click in one at a time.
inline UIKRigDefinition *McpBuildIKRig(USkeletalMesh *Mesh,
                                       const FString &PackagePath,
                                       const FString &AssetName,
                                       FString &OutError, bool bSave = true,
                                       bool *bOutSaved = nullptr) {
  if (Mesh == nullptr) {
    OutError = TEXT("No skeletal mesh to build an IK Rig from");
    return nullptr;
  }
  // CreateNewIKRigAsset uniquifies, so re-running a retarget would leave
  // IKR_Foo, IKR_Foo1, IKR_Foo2 behind and none of them the one in use.
  // A first run finds none: NoWarn keeps that from reading as a failure.
  UIKRigDefinition *Rig =
      LoadObject<UIKRigDefinition>(nullptr, *(PackagePath / AssetName), nullptr, LOAD_NoWarn);
  if (Rig == nullptr) {
    // A new rig: engine content, a caller's paths and the name are checked first (the engine call checks none).
    FString Code;
    if (!McpCheckNewAssetPath(PackagePath / AssetName, OutError, Code)) {
      return nullptr;
    }
    Rig = MCP_IKRIG_CREATE_NEW_ASSET(PackagePath, AssetName);
  } else if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Rig) ||
             McpSafeOperations::IsEngineContentPackage(Rig->GetOutermost()->GetName())) {
    OutError = FString::Printf(TEXT("The IK Rig %s is engine content or outside this caller's paths, so it is not rebuilt."), *Rig->GetPathName());
    return nullptr;
  }
  if (Rig == nullptr) {
    OutError = FString::Printf(TEXT("Could not create IK Rig %s/%s"),
                               *PackagePath, *AssetName);
    return nullptr;
  }
  if (bSave && Rig->GetOutermost()->IsDirty() && FPackageName::DoesPackageExist(Rig->GetOutermost()->GetName())) {
    OutError = TEXT("The IK Rig has unsaved changes. Save it or use another path.");
    return nullptr;
  }
  UIKRigController *Controller = UIKRigController::GetController(Rig);
  if (Controller == nullptr) {
    OutError = TEXT("IK Rig has no controller");
    return nullptr;
  }
  Controller->SetSkeletalMesh(Mesh);
  FAutoCharacterizeResults Results;
  Controller->AutoGenerateRetargetDefinition(Results);
  Controller->SetRetargetDefinition(Results.AutoRetargetDefinition.RetargetDefinition);
  Rig->MarkPackageDirty();
  // Saved here so create_ik_rig and setup_retargeting both persist what they
  // report; a rig that only exists in memory is gone with the editor session.
  // create_ik_rig's save false left it in memory only in name: it was saved.
  const bool bSaved = bSave && McpSafeOperations::McpSafeAssetSave(Rig);
  if (bOutSaved) {
    *bOutSaved = bSaved;
  }
  if (bSave && !bSaved) { OutError = TEXT("Could not save the IK Rig"); return nullptr; }
  return Rig;
}

inline UIKRetargeter *McpBuildRetargeter(UIKRigDefinition *SourceRig,
                                         UIKRigDefinition *TargetRig,
                                         const FString &PackagePath,
                                         const FString &AssetName,
                                         FString &OutError) {
  // The retargeter a run before made for this pair (this session or an earlier one, on disk) is rebuilt in place, with
  // the ops someone added to it kept: making a new package over it lost them, or, in the same session, failed.
  const FString Full = PackagePath / AssetName;
  UIKRetargeter *Retargeter = LoadObject<UIKRetargeter>(nullptr, *(Full + TEXT(".") + AssetName), nullptr, LOAD_NoWarn | LOAD_Quiet);
  const bool bExisting = Retargeter != nullptr;
  if (bExisting) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Retargeter) || McpSafeOperations::IsEngineContentPackage(Full)) {
      OutError = FString::Printf(TEXT("The IK Retargeter %s is engine content or outside this caller's paths, so it is not rebuilt."), *Full);
      return nullptr;
    }
    if (Retargeter->GetOutermost()->IsDirty()) {
      OutError = TEXT("The retargeter has unsaved changes. Save it or use another path.");
      return nullptr;
    }
    Retargeter->Modify();
  } else {
    FString Code;
    UPackage *Package = McpCreatePackageForNewAsset(Full, OutError, Code);
    if (Package == nullptr) {
      return nullptr;
    }
    Retargeter = NewObject<UIKRetargeter>(Package, UIKRetargeter::StaticClass(), FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
  }
  UIKRetargeterController *Controller =
      UIKRetargeterController::GetController(Retargeter);
  if (Controller == nullptr) {
    OutError = TEXT("IK Retargeter has no controller");
    return nullptr;
  }
  MCP_IKRETARGETER_SET_SOURCE_IKRIG(Controller, SourceRig);
  MCP_IKRETARGETER_SET_TARGET_IKRIG(Controller, TargetRig);
  // A retargeter made with NewObject starts with no ops: nothing carried the pelvis, so a crouch came out standing,
  // and the target pose was never matched to the source, so the arms hung wide. Build it the way the editor's own
  // retarget window does: the default stack (pelvis motion, FK chains, IK, root motion, curves), chains mapped below,
  // then an auto-aligned target pose with the IK pass off.
  if (!bExisting || Controller->GetNumRetargetOps() == 0) {
    Controller->AddDefaultOps();
  }
  // Exact first so identically named chains bind to their twin, then fuzzy for
  // the rest: two rigs characterized from different templates agree on most
  // chain names but not all, and an unmapped chain silently drops that limb.
  Controller->AutoMapChains(EAutoMapChainType::Exact, /*bForceRemap=*/true);
  Controller->AutoMapChains(EAutoMapChainType::Fuzzy, /*bForceRemap=*/false);
  const FName TargetPose = Controller->GetCurrentRetargetPoseName(ERetargetSourceOrTarget::Target);
  Controller->ResetRetargetPose(TargetPose, TArray<FName>(), ERetargetSourceOrTarget::Target);
  Controller->AutoAlignAllBones(ERetargetSourceOrTarget::Target);
  if (FIKRetargetRunIKRigOp *RunIK = Controller->GetFirstRetargetOpOfType<FIKRetargetRunIKRigOp>()) {
    RunIK->SetEnabled(false);
  }
  if (!bExisting) {
    FAssetRegistryModule::AssetCreated(Retargeter);
  }
  Retargeter->MarkPackageDirty();
  if (!McpSafeOperations::McpSafeAssetSave(Retargeter)) { OutError = TEXT("Could not save the retargeter"); return nullptr; }
  return Retargeter;
}

#if MCP_HAS_IKRETARGET_BATCH_INPUTS
class FJsonValue;
struct FIKRetargetBatchOperationInputs;

namespace McpAnimationHandlers {
// The clips a bake takes, put into Out: every one saved, on Source and named once, or none of them
// (McpAnimSetupRetargeting.cpp).
bool RetargetSources(const TArray<TSharedPtr<FJsonValue>> &Assets, USkeleton *Source,
                     FIKRetargetBatchOperationInputs &Out, FString &Error);
} // namespace McpAnimationHandlers
#endif

#endif // MCP_HAS_IKRIG_PIPELINE
