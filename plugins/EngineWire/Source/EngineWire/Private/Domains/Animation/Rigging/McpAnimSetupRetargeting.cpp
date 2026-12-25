#include "Domains/Animation/McpAnimActionContext.h"
#include "Domains/Animation/Rigging/McpAnimRetargetPipeline.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperations.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"
#include "Misc/PackageName.h"

// FIKRetargetBatchOperationInputs and RunBatchRetarget are 5.8+; 5.6 and 5.7
// ship only the deprecated DuplicateAndRetarget, which cannot target a folder,
// so the bake is gated separately from the rig pipeline it sits on.
#if MCP_HAS_IKRIG_PIPELINE && MCP_HAS_IKRETARGET_BATCH_INPUTS
#define MCP_HAS_IKRIG_BATCH_RETARGET 1
#include "RetargetEditor/IKRetargetBatchOperation.h"
#include "Core/Compatibility/McpCompiledFeatures.h"
MCP_COMPILED_FEATURE(IKRIG_BATCH_RETARGET)
#else
#define MCP_HAS_IKRIG_BATCH_RETARGET 0
#endif

namespace McpAnimationHandlers {

namespace {
#if MCP_HAS_IKRIG_BATCH_RETARGET
bool RetargetSources(const TArray<TSharedPtr<FJsonValue>>& Assets, USkeleton* Source, FIKRetargetBatchOperationInputs& Out, FString& Error) {
  IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
  TArray<FAssetData> Valid;
  TSet<FName> Seen;
  for (const auto& Value : Assets) {
    if (!Value || Value->Type != EJson::String || Value->AsString().IsEmpty()) { Error = TEXT("Every animation must name an asset."); return false; }
    const FString ObjectPath = McpToObjectPath(Value->AsString());
    const FAssetData Data = Registry.GetAssetByObjectPath(FSoftObjectPath(ObjectPath), false);
    UAnimationAsset* Clip = Data.IsValid() ? Cast<UAnimationAsset>(Data.GetAsset()) : nullptr;
    if (!Clip || Clip->GetSkeleton() != Source || Seen.Contains(Data.PackageName)) {
      Error = TEXT("Missing, repeated or incompatible animation: ") + ObjectPath;
      return false;
    }
    Seen.Add(Data.PackageName);
    Valid.Add(Data);
  }
  Out.AssetsToRetarget.Append(Valid);
  return !Valid.IsEmpty();
}

USkeletalMesh *ResolveMesh(const TSharedPtr<FJsonObject> &Payload,
                           const TCHAR *Field, USkeleton *Skeleton) {
  FString MeshPath;
  Payload->TryGetStringField(Field, MeshPath);
  if (!MeshPath.IsEmpty()) {
    return LoadObject<USkeletalMesh>(nullptr, *MeshPath);
  }
  return McpFindMeshForSkeleton(Skeleton);
}
#endif
} // namespace

bool HandleAnimationSetupRetargetingAction(FActionContext &Context,
               const TSharedPtr<FJsonObject> &Payload) {
#if !MCP_HAS_IKRIG_BATCH_RETARGET
  Context.Fail(TEXT("NOT_SUPPORTED"),
               TEXT("Retargeting needs UE 5.8 or later with the IKRig and IKRigEditor "
                    "modules (the batch retarget API is 5.8+)"));
  return false;
#else
  FString SourceSkeletonPath;
  FString TargetSkeletonPath;
  Payload->TryGetStringField(TEXT("sourceSkeleton"), SourceSkeletonPath);
  Payload->TryGetStringField(TEXT("targetSkeleton"), TargetSkeletonPath);
  USkeleton *SourceSkeleton =
      LoadObject<USkeleton>(nullptr, *SourceSkeletonPath);
  USkeleton *TargetSkeleton =
      LoadObject<USkeleton>(nullptr, *TargetSkeletonPath);
  if (SourceSkeleton == nullptr || TargetSkeleton == nullptr) {
    Context.Fail(TEXT("ASSET_NOT_FOUND"), TEXT("Retargeting failed - source or target skeleton not found"));
    return false;
  }

  const TArray<TSharedPtr<FJsonValue>> *AssetsArray = nullptr;
  Payload->TryGetArrayField(TEXT("assets"), AssetsArray);
  if (AssetsArray == nullptr || AssetsArray->Num() == 0) {
    Context.Fail(TEXT("MISSING_RETARGET_ASSETS"), TEXT("setup_retargeting requires at least one animation asset to retarget"));
    return false;
  }

  // The rig is built from a mesh, so a skeleton with no mesh anywhere in the
  // project cannot be retargeted at all; say which side is missing one.
  USkeletalMesh *SourceMesh =
      ResolveMesh(Payload, TEXT("sourceMesh"), SourceSkeleton);
  USkeletalMesh *TargetMesh =
      ResolveMesh(Payload, TEXT("targetMesh"), TargetSkeleton);
  if (SourceMesh == nullptr || TargetMesh == nullptr) {
    Context.Fail(TEXT("MESH_NOT_FOUND"), FString::Printf(
             TEXT("No SkeletalMesh found for the %s skeleton; pass %s"),
             SourceMesh == nullptr ? TEXT("source") : TEXT("target"),
             SourceMesh == nullptr ? TEXT("sourceMesh") : TEXT("targetMesh")));
    return false;
  }
  // The batch bake converts each retargeted frame to local space from the bone after the root
  // (FRetargetSkeleton::UpdateLocalTransformsBelowBone(0, ...)), which asserts and takes the editor
  // down on a target with a single bone: such a target has nothing below its root to retarget onto.
  if (SourceMesh->GetSkeleton() != SourceSkeleton || TargetMesh->GetSkeleton() != TargetSkeleton) {
    Context.Fail(TEXT("SKELETON_MISMATCH"), TEXT("Each mesh must use its requested skeleton.")); return false;
  }
  if (TargetMesh->GetRefSkeleton().GetNum() < 2) {
    Context.Fail(TEXT("TARGET_MESH_TOO_SIMPLE"), FString::Printf(
             TEXT("%s has only its root bone, so there is nothing to retarget onto; pass a "
                  "targetMesh with a bone hierarchy. Nothing was created."),
             *TargetMesh->GetPathName()));
    return false;
  }

  FString SavePath;
  Payload->TryGetStringField(TEXT("savePath"), SavePath);
  if (SavePath.IsEmpty()) {
    Payload->TryGetStringField(TEXT("path"), SavePath);
  }
  if (SavePath.IsEmpty()) {
    SavePath = FPackageName::GetLongPackagePath(
        SourceSkeleton->GetOutermost()->GetName());
  }
  // Trim, accept a filesystem spelling of a content folder, then run the
  // shared canonicalizer; a path that still is not a content folder is refused
  // rather than quietly redirected into the source skeleton's folder.
  SavePath.TrimStartAndEndInline();
  while (SavePath.Len() > 1 && SavePath.EndsWith(TEXT("/"))) {
    SavePath.LeftChopInline(1);
  }
  if (!FPackageName::IsValidLongPackageName(SavePath)) {
    FString Converted;
    SavePath = FPackageName::TryConvertFilenameToLongPackageName(SavePath, Converted)
                   ? Converted
                   : FString();
  }
  const FString SavePathAsGiven = SavePath;
  SavePath = SanitizeProjectRelativePath(SavePath);
  if (SavePath.IsEmpty()) {
    Context.Fail(TEXT("INVALID_PATH"), McpPathRefusalMessage(TEXT("savePath"), SavePathAsGiven));
    return false;
  }
  FIKRetargetBatchOperationInputs Inputs;
  FString InputError;
  if (!RetargetSources(*AssetsArray, SourceSkeleton, Inputs, InputError)) {
    Context.Fail(TEXT("ASSET_NOT_FOUND"), InputError); return false;
  }
  const int32 Requested = Inputs.AssetsToRetarget.Num();
  FString Suffix;
  Payload->TryGetStringField(TEXT("suffix"), Suffix);
  if (Suffix.IsEmpty()) {
    Suffix = TEXT("_Retargeted");
  }
  bool bOverwrite = false;
  Payload->TryGetBoolField(TEXT("overwrite"), bOverwrite);

  // A retargeter the caller already tuned by hand beats one built blind.
  FString RetargeterPath;
  Payload->TryGetStringField(TEXT("retargeterPath"), RetargeterPath);
  UIKRetargeter *Retargeter =
      RetargeterPath.IsEmpty()
          ? nullptr
          : LoadObject<UIKRetargeter>(nullptr, *RetargeterPath);
  if (!RetargeterPath.IsEmpty() && !Retargeter) { Context.Fail(TEXT("ASSET_NOT_FOUND"), TEXT("The requested retargeter did not load.")); return false; }
  FString BuildError;
  if (!UEditorAssetLibrary::DoesDirectoryExist(SavePath) && !UEditorAssetLibrary::MakeDirectory(SavePath)) {
    Context.Fail(TEXT("CREATE_FAILED"), TEXT("The output folder could not be created.")); return false;
  }
  if (Retargeter == nullptr) {
    const FString RigPath = SavePath / TEXT("Rigs");
    UIKRigDefinition *SourceRig = McpBuildIKRig(
        SourceMesh, RigPath,
        FString::Printf(TEXT("IKR_%s"), *SourceMesh->GetName()), BuildError);
    UIKRigDefinition *TargetRig =
        SourceRig == nullptr
            ? nullptr
            : McpBuildIKRig(TargetMesh, RigPath,
                            FString::Printf(TEXT("IKR_%s"),
                                            *TargetMesh->GetName()),
                            BuildError);
    if (TargetRig != nullptr) {
      Retargeter = McpBuildRetargeter(
          SourceRig, TargetRig, RigPath,
          FString::Printf(TEXT("RTG_%s_to_%s"), *SourceMesh->GetName(),
                          *TargetMesh->GetName()),
          BuildError);
    }
  }
  if (Retargeter == nullptr) {
    Context.Fail(TEXT("RETARGETER_BUILD_FAILED"),
                 BuildError.IsEmpty() ? TEXT("Could not build an IK Retargeter") : BuildError);
    return false;
  }

  Inputs.SourceMesh = SourceMesh;
  Inputs.TargetMesh = TargetMesh;
  Inputs.IKRetargetAsset = Retargeter;
  Inputs.Suffix = Suffix;
  Inputs.TargetPath = SavePath;
  Inputs.bUseSourcePath = false;
  Inputs.bIncludeReferencedAssets = false;
  Inputs.bOverwriteExistingFiles = bOverwrite;
  const TArray<FAssetData> Created =
      UIKRetargetBatchOperation::RunBatchRetarget(Inputs);

  if (Created.Num() != Requested) {
    Context.Fail(TEXT("NO_ASSETS_RETARGETED"), TEXT("Retargeting did not produce every requested asset; check the output folder.")); return false;
  }
  TArray<TSharedPtr<FJsonValue>> RetargetedArray;
  for (const FAssetData &Data : Created) {
    // The batch operation only marks the results dirty; without a save every
    // path reported below exists until the editor closes and not a moment
    // longer.
    UAnimationAsset* Asset = Cast<UAnimationAsset>(Data.GetAsset());
    if (!Asset || Asset->GetSkeleton() != TargetSkeleton) { Context.Fail(TEXT("INVALID_OUTPUT"), TEXT("A requested retarget did not produce a compatible clip.")); return false; }
    if (!McpSafeOperations::McpSafeAssetSave(Asset)) { Context.Fail(TEXT("SAVE_FAILED"), TEXT("Retargeted asset not saved: ") + Asset->GetPathName()); return false; }
    RetargetedArray.Add(
        MakeShared<FJsonValueString>(Data.GetObjectPathString()));
  }
  Context.bSuccess = true;
  Context.Message = TEXT("Retargeting completed");
  Context.Resp->SetArrayField(TEXT("retargetedAssets"), RetargetedArray);
  if (UObject* First = Created[0].GetAsset()) McpHandlerUtils::AddVerification(Context.Resp, First);
  Context.Resp->SetStringField(TEXT("retargeter"), Retargeter->GetPathName());
  Context.Resp->SetStringField(TEXT("sourceSkeleton"),
                               SourceSkeleton->GetPathName());
  Context.Resp->SetStringField(TEXT("targetSkeleton"),
                               TargetSkeleton->GetPathName());
  return false;
#endif
}
} // namespace McpAnimationHandlers

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_IKRIG_BATCH_RETARGET
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveRetargetInputs, "EngineWire.Preservation.RetargetInputs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveRetargetInputs::RunTest(const FString&)
{
    using namespace McpAnimationHandlers;
    FIKRetargetBatchOperationInputs Inputs;
    FString Why;
    const FString Missing = TEXT("/Game/Missing_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const TArray<TSharedPtr<FJsonValue>> Paths{MakeShared<FJsonValueString>(Missing)};
    TestFalse(TEXT("a missing clip refuses the batch"), RetargetSources(Paths, NewObject<USkeleton>(), Inputs, Why));
    TestTrue(TEXT("no partial inputs carried into rig creation"), Inputs.AssetsToRetarget.IsEmpty() && Why.Contains(Missing));
    return true;
}
#endif
