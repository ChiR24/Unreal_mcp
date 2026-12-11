// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"
#include "Misc/FrameTime.h"

class AActor;
class ULevelSequence;
class UMovieScene3DTransformSection;
struct FCameraLensSettings;

// auto_edit's view of a sequence: where an actor stands at a time as the sequence plays it.
namespace McpAutoEdit
{
/** An actor and the transform sections the sequence keys it with (none: it stays where it stands in the level). */
struct FPoseTrack
{
    AActor* Actor = nullptr;
    FTransform Rest = FTransform::Identity; // where it stands in the level
    TArray<UMovieScene3DTransformSection*> Sections;
    /** When it hangs on another actor, its sections key its place on that actor (Local, as it stands now), Mount is where
     *  it hangs from that actor's own transform, and Parent is that actor's track: the sequence moving the parent moves it. */
    FTransform Local = FTransform::Identity;
    FTransform Mount = FTransform::Identity;
    TSharedPtr<FPoseTrack> Parent;
    /** The axes its root holds in the world whatever it hangs on (absolute location, rotation, scale): Local's own. */
    bool bAbsoluteLocation = false, bAbsoluteRotation = false, bAbsoluteScale = false;
};

FPoseTrack TrackOf(ULevelSequence& Sequence, AActor& Actor);

/** Its pose in the world at Time (tick resolution): the channels (location, rotation, scale) an active section holding
 *  Time keys, the rest as it stands in the level, carried by its parent's pose then when it hangs on one (but for the
 *  axes it holds absolute, as USceneComponent composes them). A track switched off in Sequencer plays nothing. */
FTransform PoseAt(const FPoseTrack& Track, FFrameTime Time);

/** The value Sequence plays at Time on the float property Property of Actor's binding, or of a component bound under it
 *  (a cine camera's CurrentFocalLength, a camera's FieldOfView); false when no active section of such a track holds Time
 *  (a track switched off, muted included, plays nothing). */
bool KeyedFloatAt(ULevelSequence& Sequence, AActor& Actor, FName Property, FFrameTime Time, double& OutValue);

/** The focal length a cine lens plays a keyed Value at: held to the lens's own range, as its setter holds it. */
double PlayedFocalLength(const FCameraLensSettings& Lens, double Value);

/** The first display frame that plays at or after Tick. A display frame plays in a range of ticks [L, U) when its own tick
 *  lies in it, so the range plays the display frames ShownFrom(L) up to ShownFrom(U), the end left out: rounding instead
 *  would take in the frame before a range that starts between two frames, or drop the last frame of one that ends so. */
inline int64 ShownFrom(FFrameNumber Tick, const FFrameRate& Ticks, const FFrameRate& Display)
{
    return FFrameRate::TransformTime(FFrameTime(Tick), Ticks, Display).CeilToFrame().Value;
}
} // namespace McpAutoEdit
