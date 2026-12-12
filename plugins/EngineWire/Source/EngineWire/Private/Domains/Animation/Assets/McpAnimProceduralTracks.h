#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Misc/FrameRate.h"

class IAnimationDataController;
class UAnimSequence;
class UFactory;
class USkeleton;

namespace McpAnimationHandlers {
// One edit of a sequence's data model, for as long as it is in scope. A sequence compresses on a worker after each
// model change, and that worker takes the model's lock; a later change drops the running compression and waits for
// it while the game thread holds the same lock (UE 5.2: the editor hung). An edit first finishes any running
// compression, then brackets its changes so the sequence compresses once, when the edit ends.
class ENGINEWIRE_API FMcpAnimModelEdit {
public:
  FMcpAnimModelEdit(UAnimSequence &Sequence, const TCHAR *What);
  ~FMcpAnimModelEdit();
  FMcpAnimModelEdit(const FMcpAnimModelEdit &) = delete;
  FMcpAnimModelEdit &operator=(const FMcpAnimModelEdit &) = delete;

private:
  IAnimationDataController &Controller;
};
// The AssetClass asset at Path/Name: the existing one (bOutExisting) or a new one from Factory. Null, with
// OutCode/OutError set, when an asset of another type holds the name, it cannot load, or the factory fails.
ENGINEWIRE_API UObject *CreateOrReuseAnimAsset(UClass *AssetClass, UFactory *Factory, const FString &Path,
                                               const FString &Name, bool &bOutExisting, FString &OutCode,
                                               FString &OutError);
// Sets Sequence's length to NumFrames at FrameRate fps.
ENGINEWIRE_API void SetAnimSequenceFrames(UAnimSequence *Sequence, int32 NumFrames, int32 FrameRate);
// The same at any rate, a fractional one too (29.97 fps is FFrameRate(30000, 1001)).
ENGINEWIRE_API void SetAnimSequenceFrames(UAnimSequence *Sequence, int32 NumFrames, const FFrameRate &FrameRate);
// The engine's frame rate for a decimal one: 29.97 and the other broadcast rates as their exact fractions.
ENGINEWIRE_API FFrameRate McpFrameRateOf(double Rate);
// Gives Sequence a track for Bone unless it has one (bOutHad), as each engine adds one: AddBoneCurve from 5.2,
// AddBoneTrack on 5.1, AddNewRawTrack on 5.0. True when the sequence holds the track afterwards.
ENGINEWIRE_API bool McpEnsureBoneTrack(UAnimSequence *Sequence, FName Bone, bool &bOutHad);
int32 ApplyProceduralBoneTracks(UAnimSequence *NewSequence,
                                USkeleton *TargetSkeleton,
                                const TArray<TSharedPtr<FJsonValue>> &Tracks,
                                int32 NumFrames);
} // namespace McpAnimationHandlers
