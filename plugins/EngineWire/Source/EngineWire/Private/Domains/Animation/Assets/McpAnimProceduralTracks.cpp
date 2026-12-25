#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Animation/AnimSequence.h"
#if MCP_HAS_ANIM_SEQUENCE_FINISH_ASYNC_TASKS
#include "AssetCompilingManager.h"
#endif
#if MCP_HAS_ANIM_SEQUENCE_COMPILING_MANAGER
#include "Animation/IAnimationSequenceCompiler.h"
#endif
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"
#include "Factories/Factory.h"
#if __has_include("AnimData/IAnimationDataController.h")
#include "AnimData/IAnimationDataController.h"
#endif

namespace McpAnimationHandlers {
UObject *CreateOrReuseAnimAsset(UClass *AssetClass, UFactory *Factory, const FString &Path,
                                const FString &Name, bool &bOutExisting, FString &OutCode,
                                FString &OutError) {
  bOutExisting = false;
  const FString PackagePath = Path / Name;
  if (McpAssetExists(PackagePath)) {
    UObject *Existing = McpLoadAsset(PackagePath);
    if (Existing && Existing->IsA(AssetClass)) {
      bOutExisting = true;
      return Existing;
    }
    OutCode = Existing ? TEXT("ASSET_TYPE_MISMATCH") : TEXT("ASSET_LOAD_FAILED");
    OutError = Existing
        ? FString::Printf(TEXT("Cannot create %s: asset '%s' already exists as type '%s'"),
                          *AssetClass->GetName(), *PackagePath, *Existing->GetClass()->GetName())
        : FString::Printf(TEXT("Asset exists but failed to load: %s"), *PackagePath);
    return nullptr;
  }
  // CreatePackage + the factory directly: AssetTools' CreateAsset can raise dialogs nobody can answer.
  UPackage *Package = McpCreatePackageOrNull(PackagePath);
  UObject *NewAsset = Package && Factory
      ? Factory->FactoryCreateNew(AssetClass, Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn)
      : nullptr;
  if (!NewAsset) {
    OutCode = TEXT("ASSET_CREATION_FAILED");
    OutError = FString::Printf(TEXT("Failed to create %s at %s"), *AssetClass->GetName(), *PackagePath);
    return nullptr;
  }
  FAssetRegistryModule::AssetCreated(NewAsset);
  NewAsset->MarkPackageDirty();
  return NewAsset;
}

namespace {
// The engine refuses a rate that is neither a multiple nor a factor of the current one once the model holds data,
// and a new sequence starts at 30 fps: 24 was refused and the clip silently stayed at 30. A common multiple of the
// two is accepted coming from either side, so an incompatible rate is reached through it.
void SetFrameRateVia(UAnimSequence *Sequence, const FFrameRate &Target) {
  const FFrameRate Current = Sequence->GetDataModel()->GetFrameRate();
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
  // A fractional rate (29.97 is 30000/1001): first a length both grids hold exactly (1001 frames at 30 are 1000 at
  // 30000/1001), so the rate change converts without rounding, as the whole-rate case below does with one second.
  if (Target.Denominator > 1 && Target.Numerator > 0 && Current.Denominator == 1 && Current.Numerator > 0) {
    const int64 Across = static_cast<int64>(Target.Denominator) * Current.Numerator;
    const int64 Shared = FMath::GreatestCommonDivisor(static_cast<int64>(Target.Numerator), Across);
    Sequence->GetController().SetNumberOfFrames(FFrameNumber(static_cast<int32>(Across / FMath::Max<int64>(1, Shared))));
  }
#endif
  // A fractional current rate (an imported 29.97 fps clip is 30000/1001) meets a whole one too, at the rate
  // McpFrameRateBridge gives (the caller has checked it fits: McpCanReachFrameRate).
  const int64 Bridge = McpFrameRateBridge(Current, Target);
  if (Bridge > 0) {
    const int32 A = Current.Numerator / FMath::Max(1, FMath::GreatestCommonDivisor(Current.Numerator, Current.Denominator));
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
    // One second converts exactly at every whole rate (B is 1); the new clip's single 1/30 s frame does not and warned.
    // At a fractional rate the length both grids hold is A / gcd(A, FrameRate) of its frames (250 at 29.97 for 120 fps).
    Sequence->GetController().SetNumberOfFrames(FFrameNumber(static_cast<int64>(A) * Current.Denominator == Current.Numerator ? A : static_cast<int32>(Bridge / Target.Numerator)));
#endif
    Sequence->GetController().SetFrameRate(FFrameRate(static_cast<int32>(Bridge), 1));
  }
  Sequence->GetController().SetFrameRate(Target);
  // The sequence samples (and compresses) at its target rate, which a new sequence takes from the project default
  // (30; on 5.0 an unset FFrameRate, 60000 fps) and a rate change leaves alone: 60 fps over an odd frame count then fell
  // between its samples, an ensure and then an assertion in compression that took the editor down, and on 5.0 a 2 s clip
  // sampled 120001 keys (a pose library made one pose per key). A populated model sets the target to its own rate.
  Sequence->GetController().NotifyPopulated();
}
} // namespace

namespace {
void McpFinishAnimCompression(UAnimSequence *Sequence) {
  if (!Sequence) { return; }
#if MCP_HAS_ANIM_SEQUENCE_FINISH_ASYNC_TASKS
  // A new or edited sequence compresses in the background. Each model change clears its cached data and drops the
  // running compression task, and on UE 5.2 that drop waited forever on the task (the game thread hung): finish it.
  UObject *const Objects[] = {Sequence};
  FAssetCompilingManager::Get().FinishCompilationForObjects(Objects);
#endif
#if MCP_HAS_ANIM_SEQUENCE_COMPILING_MANAGER
  // Where the engine has an animation compiling manager, only it reaches a sequence's compression. Left running, a
  // compression a duplicated sequence started sampled the length it had then at the rate the edit gave it (a 6.27 s,
  // 30 fps copy rekeyed to 100 Hz fell between samples, and compression asserted), and read the model mid-edit.
  UE::Anim::IAnimSequenceCompilingManager::FinishCompilation({Sequence});
#endif
}
} // namespace

FMcpAnimModelEdit::FMcpAnimModelEdit(UAnimSequence &Sequence, const TCHAR *What)
    : Controller(Sequence.GetController()) {
  // Finished once the controller is there, which can itself start a compression of a sequence just duplicated.
  McpFinishAnimCompression(&Sequence);
  Controller.OpenBracket(FText::FromString(What));
}

FMcpAnimModelEdit::~FMcpAnimModelEdit() { Controller.CloseBracket(); }

bool SetAnimSequenceFrames(UAnimSequence *Sequence, int32 NumFrames, int32 FrameRate, FString *OutError) { return SetAnimSequenceFrames(Sequence, NumFrames, FFrameRate(FrameRate, 1), OutError); }

bool SetAnimSequenceFrames(UAnimSequence *Sequence, int32 NumFrames, const FFrameRate &FrameRate, FString *OutError) {
  if (!McpCanReachFrameRate(Sequence, FrameRate, OutError)) return false; // refused before the model is touched
  // Up to four model changes (frames, two rates, populated): each one unbracketed started a compression the next waited on.
  FMcpAnimModelEdit Edit(*Sequence, TEXT("Set Sequence Length"));
  SetFrameRateVia(Sequence, FrameRate);
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
  Sequence->GetController().SetNumberOfFrames(FFrameNumber(NumFrames));
#else
  // Through the controller on 5.0 too: SequenceLength alone left the data model at no keys, and compressing a track in
  // a sequence of no keys indexed key 0 of nothing (the editor asserted).
  Sequence->GetController().SetPlayLength(static_cast<float>(FrameRate.AsSeconds(FFrameNumber(NumFrames))));
#endif
  return true;
}

namespace {
// Fills every frame the caller did not key from its keyed neighbours: blended between two keys, held before the
// first and after the last. Left at the reference pose instead, a pose keyed at frames 0 and 20 snapped back to rest
// on frames 1-19. A channel with no keys at all keeps the reference pose it was seeded with.
template <typename T, typename BlendFn>
void FillBetweenKeys(TArray<T> &Keys, TArray<int32> Keyed, BlendFn Blend) {
  if (Keyed.Num() == 0) {
    return;
  }
  Keyed.Sort();
  for (int32 Frame = 0; Frame < Keys.Num(); ++Frame) {
    int32 Prev = INDEX_NONE;
    int32 Next = INDEX_NONE;
    for (const int32 Key : Keyed) {
      if (Key <= Frame) { Prev = Key; }
      if (Key >= Frame && Next == INDEX_NONE) { Next = Key; }
    }
    if (Prev == Frame) { continue; }
    if (Prev == INDEX_NONE) { Keys[Frame] = Keys[Next]; }
    else if (Next == INDEX_NONE) { Keys[Frame] = Keys[Prev]; }
    else { Keys[Frame] = Blend(Keys[Prev], Keys[Next], static_cast<float>(Frame - Prev) / static_cast<float>(Next - Prev)); }
  }
}
} // namespace

bool McpEnsureBoneTrack(UAnimSequence *Sequence, FName Bone, bool &bOutHad) {
  McpFinishAnimCompression(Sequence);
  IAnimationDataController &Controller = Sequence->GetController();
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
  const auto Has = [&Controller, Bone] { return Controller.GetModel()->IsValidBoneTrackName(Bone); };
#else
  const auto Has = [&Controller, Bone] { return Controller.GetModel()->FindBoneTrackByName(Bone) != nullptr; };
#endif
  bOutHad = Has();
  if (!bOutHad) {
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
    Controller.AddBoneCurve(Bone);
#else
    // Before 5.2 a new track holds no keys, and the sequence recompresses when the change is notified: compressing an
    // empty track indexes key 0 of nothing (the editor asserts on its DDC thread). One bracket adds the track with one
    // key, the bone's reference pose, a constant track, so the notify comes once it has its key.
    const USkeleton *Skeleton = Sequence->GetSkeleton();
    const int32 Index = Skeleton ? Skeleton->GetReferenceSkeleton().FindBoneIndex(Bone) : INDEX_NONE;
    const FTransform Pose = Index != INDEX_NONE ? Skeleton->GetReferenceSkeleton().GetRefBonePose()[Index] : FTransform::Identity;
    IAnimationDataController::FScopedBracket Bracket(Controller, FText::FromString(TEXT("Add Bone Track")));
    if (Controller.AddBoneTrack(Bone) != INDEX_NONE) {
      Controller.SetBoneTrackKeys(Bone, TArray<FVector>{Pose.GetLocation()}, TArray<FQuat>{Pose.GetRotation()},
                                  TArray<FVector>{Pose.GetScale3D()});
    }
#endif
  }
  return Has();
}

int32 ApplyProceduralBoneTracks(UAnimSequence *NewSequence,
                                USkeleton *TargetSkeleton,
                                const TArray<TSharedPtr<FJsonValue>> &Tracks,
                                int32 NumFrames) {
  if (!NewSequence || !TargetSkeleton) {
    return 0;
  }
  // A sequence of N frames holds N + 1 keys (frames 0..N). Writing N left every track one key short of the model,
  // and the engine drew the reference pose instead of the authored one.
  const int32 NumKeys = NumFrames + 1;

  // Every track's add and keys in one edit: compressing after each, the next change waited on it.
  const FMcpAnimModelEdit Edit(*NewSequence, TEXT("Apply Bone Tracks"));
  IAnimationDataController &Controller = NewSequence->GetController();
  int32 AppliedTrackCount = 0;
  for (const TSharedPtr<FJsonValue> &TrackValue : Tracks) {
    if (!TrackValue.IsValid() || TrackValue->Type != EJson::Object) {
      continue;
    }

    const TSharedPtr<FJsonObject> TrackObject = TrackValue->AsObject();
    if (!TrackObject.IsValid()) {
      continue;
    }

    FString BoneName;
    if (!TrackObject->TryGetStringField(TEXT("boneName"), BoneName) ||
        BoneName.IsEmpty()) {
      continue;
    }

    const FName BoneFName(*BoneName);
    const FReferenceSkeleton &RefSkeleton = TargetSkeleton->GetReferenceSkeleton();
    const int32 RefBoneIndex = RefSkeleton.FindBoneIndex(BoneFName);
    if (RefBoneIndex == INDEX_NONE) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("create_procedural_anim: Bone '%s' not found in skeleton %s"),
             *BoneName, *TargetSkeleton->GetName());
      continue;
    }

    bool bHadTrack = false;
    if (!McpEnsureBoneTrack(NewSequence, BoneFName, bHadTrack)) return INDEX_NONE;

    TArray<FVector> PositionKeys;
    TArray<FQuat> RotationKeys;
    TArray<FVector> ScaleKeys;
    // Seed every channel from the bone's REFERENCE POSE, not from zero. A bone
    // track holds a transform relative to the parent, and the reference pose is
    // where the bone lengths live: zero-filling the positions collapsed every
    // keyed bone onto its parent, so authoring a rotation-only track imploded
    // the skeleton. Channels the caller does not mention must keep the rest
    // pose, which is also what makes a partial pose (rotate the spine, leave
    // everything else) mean what it looks like it means.
    const TArray<FTransform> &RefPose = RefSkeleton.GetRefBonePose();
    const FTransform RefLocal = RefPose.IsValidIndex(RefBoneIndex)
                                    ? RefPose[RefBoneIndex]
                                    : FTransform::Identity;
    PositionKeys.Init(RefLocal.GetTranslation(), NumKeys);
    RotationKeys.Init(RefLocal.GetRotation(), NumKeys);
    ScaleKeys.Init(RefLocal.GetScale3D(), NumKeys);
    TArray<int32> PositionKeyed, RotationKeyed, ScaleKeyed;

    const TArray<TSharedPtr<FJsonValue>> *FramesArray = nullptr;
    if (TrackObject->TryGetArrayField(TEXT("frames"), FramesArray) &&
        FramesArray) {
      for (const TSharedPtr<FJsonValue> &FrameValue : *FramesArray) {
        if (!FrameValue.IsValid() || FrameValue->Type != EJson::Object) {
          continue;
        }

        const TSharedPtr<FJsonObject> FrameObject = FrameValue->AsObject();
        if (!FrameObject.IsValid()) {
          continue;
        }

        const int32 FrameIndex = GetJsonIntField(FrameObject, TEXT("frame"), 0);
        if (FrameIndex < 0 || FrameIndex >= NumKeys) {
          continue;
        }

        const TSharedPtr<FJsonObject> *LocationObject = nullptr;
        if (FrameObject->TryGetObjectField(TEXT("location"), LocationObject) &&
            LocationObject && LocationObject->IsValid()) {
          double X = 0.0, Y = 0.0, Z = 0.0;
          (*LocationObject)->TryGetNumberField(TEXT("x"), X);
          (*LocationObject)->TryGetNumberField(TEXT("y"), Y);
          (*LocationObject)->TryGetNumberField(TEXT("z"), Z);
          PositionKeys[FrameIndex] = FVector(static_cast<float>(X),
                                             static_cast<float>(Y),
                                             static_cast<float>(Z));
          PositionKeyed.AddUnique(FrameIndex);
        }

        const TSharedPtr<FJsonObject> *RotationObject = nullptr;
        if (FrameObject->TryGetObjectField(TEXT("rotation"), RotationObject) &&
            RotationObject && RotationObject->IsValid()) {
          const TSharedPtr<FJsonObject> RotationJson = *RotationObject;
          if (RotationJson->HasField(TEXT("w"))) {
            double X = 0.0, Y = 0.0, Z = 0.0, W = 1.0;
            RotationJson->TryGetNumberField(TEXT("x"), X);
            RotationJson->TryGetNumberField(TEXT("y"), Y);
            RotationJson->TryGetNumberField(TEXT("z"), Z);
            RotationJson->TryGetNumberField(TEXT("w"), W);
            RotationKeys[FrameIndex] = FQuat(static_cast<float>(X),
                                             static_cast<float>(Y),
                                             static_cast<float>(Z),
                                             static_cast<float>(W));
          } else {
            double Pitch = 0.0, Yaw = 0.0, Roll = 0.0;
            RotationJson->TryGetNumberField(TEXT("pitch"), Pitch);
            RotationJson->TryGetNumberField(TEXT("yaw"), Yaw);
            RotationJson->TryGetNumberField(TEXT("roll"), Roll);
            RotationKeys[FrameIndex] =
                FRotator(static_cast<float>(Pitch), static_cast<float>(Yaw),
                         static_cast<float>(Roll))
                    .Quaternion();
          }
          RotationKeyed.AddUnique(FrameIndex);
        }

        // "Bend this bone 20 degrees" is what posing actually means, and it
        // cannot be said with an absolute local rotation unless the caller
        // already knows the bone's rest orientation -- which for a MetaHuman
        // spine is neither identity nor guessable. rotationDelta composes onto
        // the rest pose instead. An explicit `rotation` still wins.
        const TSharedPtr<FJsonObject> *DeltaObject = nullptr;
        if (!(RotationObject && RotationObject->IsValid()) &&
            FrameObject->TryGetObjectField(TEXT("rotationDelta"), DeltaObject) &&
            DeltaObject && DeltaObject->IsValid()) {
          double Pitch = 0.0, Yaw = 0.0, Roll = 0.0;
          (*DeltaObject)->TryGetNumberField(TEXT("pitch"), Pitch);
          (*DeltaObject)->TryGetNumberField(TEXT("yaw"), Yaw);
          (*DeltaObject)->TryGetNumberField(TEXT("roll"), Roll);
          RotationKeys[FrameIndex] =
              RefLocal.GetRotation() *
              FRotator(static_cast<float>(Pitch), static_cast<float>(Yaw),
                       static_cast<float>(Roll))
                  .Quaternion();
          RotationKeyed.AddUnique(FrameIndex);
        }

        const TSharedPtr<FJsonObject> *ScaleObject = nullptr;
        if (FrameObject->TryGetObjectField(TEXT("scale"), ScaleObject) &&
            ScaleObject && ScaleObject->IsValid()) {
          double X = 1.0, Y = 1.0, Z = 1.0;
          (*ScaleObject)->TryGetNumberField(TEXT("x"), X);
          (*ScaleObject)->TryGetNumberField(TEXT("y"), Y);
          (*ScaleObject)->TryGetNumberField(TEXT("z"), Z);
          ScaleKeys[FrameIndex] = FVector(static_cast<float>(X),
                                          static_cast<float>(Y),
                                          static_cast<float>(Z));
          ScaleKeyed.AddUnique(FrameIndex);
        }
      }
    }

    FillBetweenKeys(PositionKeys, PositionKeyed, [](const FVector &A, const FVector &B, float T) { return FMath::Lerp(A, B, T); });
    FillBetweenKeys(RotationKeys, RotationKeyed, [](const FQuat &A, const FQuat &B, float T) { return FQuat::Slerp(A, B, T); });
    FillBetweenKeys(ScaleKeys, ScaleKeyed, [](const FVector &A, const FVector &B, float T) { return FMath::Lerp(A, B, T); });
    if (!Controller.SetBoneTrackKeys(BoneFName, PositionKeys, RotationKeys, ScaleKeys)) return INDEX_NONE;
    ++AppliedTrackCount;
  }

  return AppliedTrackCount;
}
} // namespace McpAnimationHandlers
