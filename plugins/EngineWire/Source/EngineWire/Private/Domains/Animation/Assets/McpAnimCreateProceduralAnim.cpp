#include "Domains/Animation/McpAnimActionContext.h"
#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Safety/McpSafeOperations.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Animation/AnimSequence.h"
#include "UObject/StrongObjectPtr.h"
#if __has_include("AnimData/IAnimationDataController.h")
#include "AnimData/IAnimationDataController.h"
#endif
#include "Animation/Skeleton.h"
#include "EditorAssetLibrary.h"
#include "Factories/AnimSequenceFactory.h"

namespace McpAnimationHandlers {
static bool McpValidBoneKeys(const TArray<TSharedPtr<FJsonValue>>& Tracks, int32 Frames) {
  if (Tracks.IsEmpty() || int64(Frames + 1) * Tracks.Num() > 4000000) return false;
  TSet<FName> Bones;
  for (const auto& Value : Tracks) {
    const TSharedPtr<FJsonObject>* Track = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Keys = nullptr;
    FString Bone;
    if (!Value || !Value->TryGetObject(Track) || !(*Track)->TryGetStringField(TEXT("boneName"), Bone) ||
        Bone.IsEmpty() || Bones.Contains(FName(*Bone)) || !(*Track)->TryGetArrayField(TEXT("frames"), Keys) || Keys->IsEmpty()) return false;
    Bones.Add(FName(*Bone));
    TSet<int32> Seen;
    for (const auto& Key : *Keys) {
      const TSharedPtr<FJsonObject>* Frame = nullptr;
      double At = 0;
      if (!Key || !Key->TryGetObject(Frame) || !(*Frame)->HasTypedField<EJson::Number>(TEXT("frame")) ||
          !(*Frame)->TryGetNumberField(TEXT("frame"), At) || !FMath::IsFinite(At) || At < 0 || At > Frames ||
          At != FMath::FloorToDouble(At) || Seen.Contains(int32(At))) return false;
      Seen.Add(int32(At));
      if ((*Frame)->HasField(TEXT("rotation")) && (*Frame)->HasField(TEXT("rotationDelta"))) return false;
      bool bKeyed = false;
      for (const FString& Field : {FString(TEXT("location")), FString(TEXT("rotation")), FString(TEXT("rotationDelta")), FString(TEXT("scale"))}) {
        if (!(*Frame)->HasField(Field)) continue;
        const TSharedPtr<FJsonObject>* Axis = nullptr;
        if (!(*Frame)->TryGetObjectField(Field, Axis) || (*Axis)->Values.IsEmpty()) return false;
        const bool bQuat = Field == TEXT("rotation") && (*Axis)->HasField(TEXT("w"));
        const FString Allow = bQuat ? TEXT("|x|y|z|w|") : Field.StartsWith(TEXT("rotation")) ? TEXT("|pitch|yaw|roll|") : TEXT("|x|y|z|");
        double Norm = 0;
        for (const auto& V : (*Axis)->Values) {
          const FString Name(*V.Key);
          if (Name.Contains(TEXT("|")) || !Allow.Contains(TEXT("|") + Name + TEXT("|"), ESearchCase::CaseSensitive) || !V.Value ||
              V.Value->Type != EJson::Number || !FMath::IsFinite(float(V.Value->AsNumber()))) return false;
          Norm += FMath::Square(V.Value->AsNumber());
        }
        if (bQuat && FMath::Abs(Norm - 1.0) > 0.001) return false;
        bKeyed = true;
      }
      if (!bKeyed) return false;
    }
  }
  return true;
}

static bool RestoreTracks(UAnimSequence* Sequence, UAnimSequence* Backup) {
  const auto* Model = Backup->GetDataModel();
  const FMcpAnimModelEdit RestoreEdit(*Sequence, TEXT("Restore prior tracks"));
  Sequence->GetController().RemoveAllBoneTracks();
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
  const int32 Frames = Model->GetNumberOfFrames();
#else
  const int32 Frames = Model->GetFrameRate().AsFrameNumber(Model->GetPlayLength()).Value;
#endif
  if (!SetAnimSequenceFrames(Sequence, Frames, Model->GetFrameRate())) return false;
  TArray<FName> Names;
#if MCP_HAS_ANIM_DATA_MODEL_BONE_TRACK_NAMES
  Model->GetBoneTrackNames(Names);
#else
  for (const auto& Track : Model->GetBoneAnimationTracks()) Names.Add(Track.Name);
#endif
  for (const FName Bone : Names) {
    bool bHad = false;
    if (!McpEnsureBoneTrack(Sequence, Bone, bHad)) return false;
#if MCP_HAS_ANIM_DATA_MODEL_BONE_TRACK_NAMES
    TArray<FTransform> Keys;
    Model->GetBoneTrackTransforms(Bone, Keys);
    TArray<FVector> Positions, Scales;
    TArray<FQuat> Rotations;
    for (const FTransform& Key : Keys) {
      Positions.Add(Key.GetTranslation()); Rotations.Add(Key.GetRotation()); Scales.Add(Key.GetScale3D());
    }
    if (!Sequence->GetController().SetBoneTrackKeys(Bone, Positions, Rotations, Scales)) return false;
#else
    const auto& Keys = Model->GetBoneTrackByName(Bone).InternalTrackData;
    if (!Sequence->GetController().SetBoneTrackKeys(Bone, Keys.PosKeys, Keys.RotKeys, Keys.ScaleKeys)) return false;
#endif
  }
  return true;
}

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
  const double FrameCount = GetJsonNumberField(Payload, TEXT("numFrames"), 30.0), Rate = GetJsonNumberField(Payload, TEXT("frameRate"), 30.0);
  if (!(FrameCount >= 1 && FrameCount <= 1000000 && Rate >= 1 && Rate <= 100000 && FrameCount == FMath::FloorToDouble(FrameCount) && Rate == FMath::FloorToDouble(Rate)) ||
      !McpValidBoneKeys(*BoneTracksArray, int32(FrameCount))) {
    Context.Fail(TEXT("INVALID_ARGUMENT"), TEXT("Check frame count, rate and unique bone tracks: each frame needs an in-range integer index and finite transform keys."));
    return false;
  }
  const int32 NumFrames = int32(FrameCount), FrameRate = int32(Rate);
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
  const auto Copy = [&]() {
    auto* Clip = DuplicateObject<UAnimSequence>(Sequence, GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UAnimSequence::StaticClass()));
    if (Clip) Clip->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
    return Clip;
  };
  const auto Key = [&](UAnimSequence* Clip) {
    const FMcpAnimModelEdit TrackEdit(*Clip, TEXT("Replace procedural tracks"));
    Clip->GetController().RemoveAllBoneTracks();
    return SetAnimSequenceFrames(Clip, NumFrames, FrameRate, &RateError) &&
        ApplyProceduralBoneTracks(Clip, TargetSkeleton, *BoneTracksArray, NumFrames) == BoneTracksArray->Num();
  };
  TStrongObjectPtr<UAnimSequence> Backup;
  if (bExisting) {
    TStrongObjectPtr<UAnimSequence> Trial(Copy());
    if (!Trial.IsValid() || !Key(Trial.Get()) || !Sequence->GetDataModel()) {
      Context.Fail(TEXT("TRACK_REJECTED"), TEXT("Staged animation did not accept all keys. Original unchanged."));
      return false;
    }
    Backup.Reset(Copy());
    if (!Backup.IsValid() || !Backup->GetDataModel()) { Context.Fail(TEXT("BACKUP_FAILED"), TEXT("Could not preserve prior tracks.")); return false; }
    Sequence->Modify();
  }
  const auto Abort = [&](const TCHAR* Failure) {
    const bool bRecovered = bExisting ? RestoreTracks(Sequence, Backup.Get()) : McpSafeOperations::McpDeleteAssetAndFile(Sequence->GetOutermost()->GetName());
    if (bRecovered && bExisting) Sequence->PostEditChange();
    Resp->SetBoolField(TEXT("rolledBack"), bRecovered);
    Context.Fail(bRecovered ? Failure : TEXT("ROLLBACK_INCOMPLETE"), bRecovered ? TEXT("Animation change refused and reverted.") : TEXT("Animation was not committed; inspect the clip before saving."));
    return false;
  };
  if (!Key(Sequence)) return Abort(TEXT("TRACK_REJECTED"));
  const int32 AppliedTrackCount = BoneTracksArray->Num();
  Sequence->PostEditChange();
  Sequence->MarkPackageDirty();
  if (GetJsonBoolField(Payload, TEXT("save"), true)) {
    if (!McpSafeOperations::McpSafeAssetSave(Sequence)) return Abort(TEXT("SAVE_FAILED"));
    McpSkeletonHandlers::SaveSkeletonWithDependent(TargetSkeleton, Resp);
  }
  Context.bSuccess = true;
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

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveMalformedKeys, "EngineWire.Preservation.MalformedKeys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveMalformedKeys::RunTest(const FString&)
{
    const auto Valid = [](const TCHAR* Text) {
        TSharedPtr<FJsonObject> Track;
        return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text)), Track) &&
            McpAnimationHandlers::McpValidBoneKeys({MakeShared<FJsonValueObject>(Track)}, 5);
    };
    TestTrue(TEXT("endpoint retained"), Valid(TEXT(R"({"boneName":"root","frames":[{"frame":5,"location":{"x":2}}]})")));
    TestFalse(TEXT("out of range"), Valid(TEXT(R"({"boneName":"root","frames":[{"frame":6,"location":{"x":2}}]})")));
    TestFalse(TEXT("a bad key cancels the track"), Valid(TEXT(R"({"boneName":"root","frames":[{"frame":1,"location":{"x":2}},{"frame":2}]})")));
    TestFalse(TEXT("missing bone"), Valid(TEXT(R"({"frames":[{"frame":1,"location":{"x":2}}]})")));
    return true;
}
#endif
