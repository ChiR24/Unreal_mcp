// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameTime.h"

class AActor;
class ULevelSequence;
class UMovieScene3DTransformSection;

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
    bool bAbsoluteLocation = false; // the root component's axes: absolute ones do not inherit the parent's
    bool bAbsoluteRotation = false;
    bool bAbsoluteScale = false;
    TSharedPtr<FPoseTrack> Parent;
};

FPoseTrack TrackOf(ULevelSequence& Sequence, AActor& Actor);

/** Its pose in the world at Time (tick resolution): the channels (location, rotation, scale) an active section holding
 *  Time keys, the rest as it stands in the level, carried by its parent's pose then when it hangs on one. */
FTransform PoseAt(const FPoseTrack& Track, FFrameTime Time);

/** The value Sequence plays at Time on the float property Property of Actor's binding, or of a component bound under it
 *  (a cine camera's CurrentFocalLength, a camera's FieldOfView); false when no active section of such a track holds Time. */
bool KeyedFloatAt(ULevelSequence& Sequence, AActor& Actor, FName Property, FFrameTime Time, double& OutValue);
} // namespace McpAutoEdit
