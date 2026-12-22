#include "Domains/Animation/McpAnimActionContext.h"
#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Safety/McpSafeOperations.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "EditorAssetLibrary.h"
#include "Factories/AnimSequenceFactory.h"

namespace McpAnimationHandlers {
bool HandleAnimationCreateProceduralAnimAction(FActionContext &Context,
               const TSharedPtr<FJsonObject> &Payload) {
  TSharedPtr<FJsonObject> &Resp = Context.Resp;
  const FString Name = GetJsonStringField(Payload, TEXT("name"));
  const FString RequestedPath = McpGetFirstStringField(Payload, {TEXT("savePath"), TEXT("path")});
  const FString SavePath = RequestedPath.IsEmpty() ? FString(TEXT("/Game/Animations")) : RequestedPath;
  const FString SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
  const TArray<TSharedPtr<FJsonValue>> *BoneTracksArray = nullptr;
  if (Name.IsEmpty() || SkeletonPath.IsEmpty() ||
      !Payload->TryGetArrayField(TEXT("boneTracks"), BoneTracksArray) || !BoneTracksArray) {
    Context.Fail(TEXT("INVALID_ARGUMENT"),
                 Name.IsEmpty() ? TEXT("name field required for procedural animation creation")
                 : SkeletonPath.IsEmpty() ? TEXT("skeletonPath is required for create_procedural_anim")
                                          : TEXT("boneTracks array is required for create_procedural_anim"));
    return false;
  }
  const int32 NumFrames = FMath::Max(1, static_cast<int32>(GetJsonNumberField(Payload, TEXT("numFrames"), 30.0)));
  const int32 FrameRate = FMath::Max(1, static_cast<int32>(GetJsonNumberField(Payload, TEXT("frameRate"), 30.0)));
  USkeleton *TargetSkeleton = LoadObject<USkeleton>(nullptr, *SkeletonPath, nullptr, LOAD_NoWarn);
  if (!TargetSkeleton) {
    Context.Fail(TEXT("LOAD_FAILED"), TEXT("Failed to load skeleton for procedural animation"));
    return false;
  }
  // A track naming a bone the skeleton lacks was skipped with a log line and the clip saved without it, "created with 0
  // tracks" when none matched. Every bone is checked first, and nothing is made while one is missing.
  TArray<FString> Missing;
  for (const TSharedPtr<FJsonValue> &Track : *BoneTracksArray) {
    const TSharedPtr<FJsonObject> *TrackObject = nullptr;
    FString Bone;
    if (Track.IsValid() && Track->TryGetObject(TrackObject) && (*TrackObject)->TryGetStringField(TEXT("boneName"), Bone) &&
        !Bone.IsEmpty() && TargetSkeleton->GetReferenceSkeleton().FindBoneIndex(FName(*Bone)) == INDEX_NONE) {
      Missing.AddUnique(Bone);
    }
  }
  if (Missing.Num() > 0) {
    Context.Fail(TEXT("BONE_NOT_FOUND"),
                 FString::Printf(TEXT("%s has no bone %s (get_skeleton_info info bones lists them); nothing was created."),
                                 *TargetSkeleton->GetName(), *FString::Join(Missing, TEXT(", "))));
    return false;
  }

  UAnimSequenceFactory *Factory = NewObject<UAnimSequenceFactory>();
  Factory->TargetSkeleton = TargetSkeleton;
  bool bExisting = false;
  FString Code;
  FString Error;
  UAnimSequence *Sequence = Cast<UAnimSequence>(CreateOrReuseAnimAsset(
      UAnimSequence::StaticClass(), Factory, SavePath, Name, bExisting, Code, Error));
  if (!Sequence) {
    Context.Fail(*Code, Error);
    return false;
  }
  Resp->SetBoolField(TEXT("existingAsset"), bExisting);
  McpHandlerUtils::AddVerification(Resp, Sequence);
  // An existing clip used to come back as success with none of the new keys in it. It is re-keyed instead, from
  // empty, so a bone the new tracks leave out does not keep the old version's motion; its additive settings stay.
  if (bExisting && Sequence->GetSkeleton() != TargetSkeleton) {
    Context.Fail(TEXT("SKELETON_MISMATCH"),
                 FString::Printf(TEXT("%s already exists on skeleton %s; re-keying it onto %s is refused"), *Name,
                                 *GetPathNameSafe(Sequence->GetSkeleton()), *TargetSkeleton->GetPathName()));
    return false;
  }
  // The rate is checked before anything is changed: a rate the clip cannot reach leaves an existing clip as it was, and
  // a clip this call made is removed.
  FString RateError;
  if (!McpCanReachFrameRate(Sequence, FFrameRate(FrameRate, 1), &RateError)) {
    // The clip made here can be refused removal (Play in Editor runs): the refusal then names it, as it stays.
    if (!bExisting && !McpSafeOperations::McpDeleteAssetAndFile(Sequence->GetOutermost()->GetName())) {
      RateError.RemoveFromEnd(TEXT(" Nothing was changed."));
      RateError += FString::Printf(TEXT(" The clip this call made, %s, could not be removed again%s and stays, empty: delete it, or call again with a frameRate it reaches."),
                                   *Sequence->GetPathName(), McpHandlerUtils::IsPlaySessionRunning() ? TEXT(" while Play in Editor runs") : TEXT(""));
    }
    Context.Fail(TEXT("INVALID_FRAME_RATE"), RateError);
    return false;
  }
  Context.bSuccess = true;
  if (bExisting) {
    Sequence->Modify();
    Sequence->GetController().RemoveAllBoneTracks();
  }

  if (!SetAnimSequenceFrames(Sequence, NumFrames, FrameRate, &RateError)) {
    Context.bSuccess = false;
    Context.Fail(TEXT("INVALID_FRAME_RATE"), RateError);
    return false;
  }
  const int32 AppliedTrackCount = ApplyProceduralBoneTracks(Sequence, TargetSkeleton, *BoneTracksArray, NumFrames);
  Sequence->PostEditChange();
  Sequence->MarkPackageDirty();
  if (GetJsonBoolField(Payload, TEXT("save"), true)) {
    McpSafeOperations::McpSafeAssetSave(Sequence);
    McpSkeletonHandlers::SaveSkeletonWithDependent(TargetSkeleton, Resp);
  }
  Context.Message = FString::Printf(TEXT("Procedural animation '%s' %s with %d tracks"), *Name,
                                    bExisting ? TEXT("re-keyed") : TEXT("created"), AppliedTrackCount);
  Resp->SetStringField(TEXT("assetPath"), Sequence->GetPathName());
  Resp->SetStringField(TEXT("skeletonPath"), TargetSkeleton->GetPathName());
  Resp->SetNumberField(TEXT("numFrames"), NumFrames);
  Resp->SetNumberField(TEXT("frameRate"), FrameRate);
  Resp->SetNumberField(TEXT("appliedTrackCount"), AppliedTrackCount);
  return false;
}
} // namespace McpAnimationHandlers
