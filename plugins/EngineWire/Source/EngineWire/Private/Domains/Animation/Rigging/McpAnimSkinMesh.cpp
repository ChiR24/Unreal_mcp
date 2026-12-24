#include "Domains/Animation/McpAnimActionContext.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Safety/McpSafeOperations.h"
#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

// MeshAssetFunctions.h has shipped since 5.0, but MeshBoneWeightFunctions.h
// arrived in 5.2, TransferBoneWeightsFromMesh in 5.3 and bUseOriginalVertexOrder
// in 5.5, so the gate sits at the first engine where every call below exists.
#if __has_include("GeometryScript/MeshAssetFunctions.h") && \
    __has_include("GeometryScript/MeshBoneWeightFunctions.h") && \
    MCP_HAS_GEOMETRY_SCRIPT_SKIN_BINDING_API
#define MCP_HAS_GEOMETRY_SCRIPT 1
#include "Domains/Geometry/McpGeometryScriptGuard.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "GeometryScript/MeshBoneWeightFunctions.h"
#include "UDynamicMesh.h"
#include "Core/Compatibility/McpCompiledFeatures.h"
#include "Domains/Skeleton/SkinWeights/McpSmoothBindingOptions.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"
MCP_COMPILED_FEATURE(GEOMETRY_SCRIPT_BONE_WEIGHTS)
#else
#define MCP_HAS_GEOMETRY_SCRIPT 0
#endif

namespace McpAnimationHandlers {

// A garment parented to an actor is still rigid: it holds its shape while the
// body underneath animates, so arms push through sleeves and the hem stays put
// while the legs move. Clothing has to be skinned to the same skeleton as the
// body to move with it. Transferring weights from the body mesh beats computing
// them fresh wherever the garment hugs the body, because it inherits exactly
// the deformation the body already has; smooth binding is the fallback for when
// there is no dressed mesh to copy from.
bool HandleAnimationSkinMeshToSkeletonAction(FActionContext &Context,
               const TSharedPtr<FJsonObject> &Payload) {
#if !MCP_HAS_GEOMETRY_SCRIPT
  Context.Fail(TEXT("NOT_SUPPORTED"), TEXT("Skinning needs the GeometryScripting plugin on UE 5.5 or later"));
  return false;
#else
  if (!McpGeometryScriptReady()) {
    Context.Fail(McpGeometryScriptMissingCode, McpGeometryScriptMissing);
    return false;
  }

  FString StaticMeshPath;
  FString SkeletonPath;
  FString OutputPath;
  FString SourceSkeletalMeshPath;
  Payload->TryGetStringField(TEXT("staticMeshPath"), StaticMeshPath);
  FString SourceSkeletalPath;
  Payload->TryGetStringField(TEXT("skeletalMeshPath"), SourceSkeletalPath);
  Payload->TryGetStringField(TEXT("skeletonPath"), SkeletonPath);
  Payload->TryGetStringField(TEXT("outputPath"), OutputPath);
  Payload->TryGetStringField(TEXT("sourceSkeletalMesh"), SourceSkeletalMeshPath);
  FGeometryScriptSmoothBoneWeightsOptions BindingOptions;
  FString BindingError;
  if (!McpReadSmoothBindingOptions(Payload, BindingOptions, BindingError)) {
    Context.Fail(TEXT("INVALID_ARGUMENT"), BindingError);
    return false;
  }

  UStaticMesh *Garment = LoadObject<UStaticMesh>(nullptr, *StaticMeshPath);
  // A whole dressed character usually ships as a SkeletalMesh on a rig that
  // will not retarget -- rigify and its hundreds of DEF/ORG/MCH bones being
  // the common case. Re-skinning that geometry onto a rig that DOES drive
  // cleanly is the way to use the clothes without fighting the donor rig.
  USkeletalMesh *Donor =
      SourceSkeletalPath.IsEmpty()
          ? nullptr
          : LoadObject<USkeletalMesh>(nullptr, *SourceSkeletalPath);
  USkeleton *Skeleton = LoadObject<USkeleton>(nullptr, *SkeletonPath);
  if ((Garment == nullptr && Donor == nullptr) || Skeleton == nullptr ||
      OutputPath.IsEmpty()) {
    Context.Fail(TEXT("INVALID_ARGUMENT"), TEXT("staticMeshPath or skeletalMeshPath, plus skeletonPath and outputPath, are required"));
    return false;
  }
  // The same canonicalizer every other write path uses; without it an
  // outputPath with traversal, an unmounted root or stray whitespace reached
  // CreatePackage and the save wrapper unchecked.
  const FString OutputPathAsGiven = OutputPath.TrimStartAndEnd();
  OutputPath = SanitizeProjectRelativePath(OutputPath.TrimStartAndEnd());
  if (OutputPath.IsEmpty()) {
    Context.Fail(TEXT("INVALID_PATH"), McpPathRefusalMessage(TEXT("outputPath"), OutputPathAsGiven));
    return false;
  }

  UDynamicMesh *Mesh = NewObject<UDynamicMesh>();
  EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
  if (Donor != nullptr) {
    UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromSkeletalMesh(
        Donor, Mesh, FGeometryScriptCopyMeshFromAssetOptions(),
        FGeometryScriptMeshReadLOD(), Outcome);
  } else {
    McpHandlerUtils::NoteMeshSource(Garment);
    UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromStaticMesh(
        Garment, Mesh, FGeometryScriptCopyMeshFromAssetOptions(),
        FGeometryScriptMeshReadLOD(), Outcome);
  }
  if (Outcome != EGeometryScriptOutcomePins::Success) {
    Context.Fail(TEXT("MESH_READ_FAILED"), FString::Printf(TEXT("Could not read geometry from %s"),
                 Donor != nullptr ? *SourceSkeletalPath : *StaticMeshPath));
    return false;
  }

  USkeletalMesh *Dressed =
      SourceSkeletalMeshPath.IsEmpty()
          ? nullptr
          : LoadObject<USkeletalMesh>(nullptr, *SourceSkeletalMeshPath);
  if (Dressed != nullptr) {
    UDynamicMesh *Body = NewObject<UDynamicMesh>();
    EGeometryScriptOutcomePins BodyOutcome = EGeometryScriptOutcomePins::Failure;
    UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromSkeletalMesh(
        Dressed, Body, FGeometryScriptCopyMeshFromAssetOptions(),
        FGeometryScriptMeshReadLOD(), BodyOutcome);
    if (BodyOutcome == EGeometryScriptOutcomePins::Success) {
      UGeometryScriptLibrary_MeshBoneWeightFunctions::TransferBoneWeightsFromMesh(
          Body, Mesh, FGeometryScriptTransferBoneWeightsOptions());
    } else {
      Dressed = nullptr;
    }
  }
  if (Dressed == nullptr) {
    UGeometryScriptLibrary_MeshBoneWeightFunctions::ComputeSmoothBoneWeights(
        Mesh, Skeleton, BindingOptions);
  }

  FString CreateError, CreateCode;
  UPackage* Package = McpCreatePackageForNewAsset(OutputPath, CreateError, CreateCode);
  if (!Package) {
    Context.Fail(*CreateCode, CreateError);
    return false;
  }
  const FString AssetName = FPackageName::GetShortName(OutputPath);
  USkeletalMesh *Skinned = NewObject<USkeletalMesh>(
      Package, USkeletalMesh::StaticClass(), FName(*AssetName),
      RF_Public | RF_Standalone | RF_Transactional);
  // Setting the Skeleton pointer alone leaves the mesh without a reference
  // skeleton, and SkeletalRender asserts NumRefBasesInvMatrix != 0 the moment
  // anything draws it -- including the Content Browser thumbnail, which takes
  // the editor down rather than failing the call.
  Skinned->SetSkeleton(Skeleton);
  Skinned->SetRefSkeleton(Skeleton->GetReferenceSkeleton());
  Skinned->CalculateInvRefMatrices();
  EGeometryScriptOutcomePins WriteOutcome = EGeometryScriptOutcomePins::Failure;
  FGeometryScriptCopyMeshToAssetOptions WriteOptions;
  // Recomputing normals and tangents throws away the basis the source
  // already had, and reordering vertices breaks the correspondence the UVs
  // depend on -- the garment then samples one texel and renders flat,
  // which reads as a missing texture rather than a mangled mesh.
  WriteOptions.bEnableRecomputeNormals = false;
  WriteOptions.bEnableRecomputeTangents = false;
  WriteOptions.bUseOriginalVertexOrder = true;
  UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshToSkeletalMesh(
      Mesh, Skinned, WriteOptions, FGeometryScriptMeshWriteLOD(), WriteOutcome);
  if (WriteOutcome != EGeometryScriptOutcomePins::Success) {
    Context.Fail(TEXT("MESH_WRITE_FAILED"), FString::Printf(TEXT("Could not write the skinned mesh to %s"), *OutputPath));
    return false;
  }

  // The garment keeps the source materials; without them it renders as the
  // default checker and looks like a different failure than it is.
  if (Donor != nullptr) {
    Skinned->SetMaterials(Donor->GetMaterials());
  } else {
    for (const FStaticMaterial &Slot : Garment->GetStaticMaterials()) {
      Skinned->GetMaterials().Add(FSkeletalMaterial(Slot.MaterialInterface));
    }
  }
  Skinned->CalculateInvRefMatrices();
  Skinned->PostEditChange();
  FAssetRegistryModule::AssetCreated(Skinned);
  Skinned->MarkPackageDirty();
  // A material a static mesh used has never drawn on a skeletal mesh: without
  // that usage flag Play and a cooked game draw the default material there.
  TArray<UMaterialInterface *> SlotMaterials;
  for (const FSkeletalMaterial &Slot : Skinned->GetMaterials()) {
    SlotMaterials.Add(Slot.MaterialInterface);
  }
  const McpMaterialUsage::FEnsured Usage =
      McpMaterialUsage::Ensure(SlotMaterials, MATUSAGE_SkeletalMesh);
  bool bSave = true;
  Payload->TryGetBoolField(TEXT("save"), bSave);
  if (bSave) {
    McpSafeOperations::McpSafeAssetSave(Skinned);
    McpSkeletonHandlers::SaveSkeletonWithDependent(Skeleton, Context.Resp);
    for (UMaterialInterface *Owner : Usage.Set) {
      McpSafeOperations::McpSafeAssetSave(Owner);
    }
  }
  TArray<FString> UsageSet;
  for (const UMaterialInterface *Owner : Usage.Set) {
    UsageSet.Add(Owner->GetPathName());
  }
  Context.Resp->SetArrayField(TEXT("skeletalUsageSet"), McpHandlerUtils::ToJsonStringArray(UsageSet));
  Context.Resp->SetArrayField(TEXT("skeletalUsageMissing"), McpHandlerUtils::ToJsonStringArray(Usage.Missing));

  Context.bSuccess = true;
  Context.Message = Usage.Missing.Num() == 0
      ? FString(TEXT("Mesh skinned to skeleton"))
      : FString::Printf(TEXT("Mesh skinned to skeleton; %d material(s) still lack the skeletal mesh usage and draw the default material in Play: %s"),
                        Usage.Missing.Num(), *FString::Join(Usage.Missing, TEXT("; ")));
  Context.Resp->SetStringField(TEXT("assetPath"), Skinned->GetPathName());
  Context.Resp->SetStringField(TEXT("skeletonPath"), Skeleton->GetPathName());
  Context.Resp->SetStringField(TEXT("weights"),
                               Dressed != nullptr ? TEXT("transferred")
                                                  : TEXT("smooth"));
  if (Dressed == nullptr) {
    Context.Resp->SetStringField(TEXT("binding"), McpSmoothBindingLabel(BindingOptions));
  }
  return false;
#endif
}
} // namespace McpAnimationHandlers
