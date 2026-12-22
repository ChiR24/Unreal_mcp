// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"

class AActor;
class ULevelSequence;
class UMovieScene3DTransformSection;
class USceneComponent;
class UWorld;

namespace McpCameraPath
{
/** The parts of the level's actors as the sequence plays them, for what the camera path's check does not play itself: the
 *  actors the sequence spawns, shows or hides, or moves a part of on its own. */
class FPlayedParts
{
public:
    FPlayedParts(ULevelSequence& Sequence, UWorld& World);

    /** The actors the sequence changes in one of those ways within its playback range, and what hangs below them. An
     *  actor's own transform track is no such change (FScene::FindMoved plays it). */
    const TArray<AActor*>& Changed() const { return Actors; }

    /** Whether a mesh part of Actor that may draw comes within Region: where the sequence has it at a display frame from
     *  First to Last, or, when bStands (the level's queries read Actor where it stands), where it stands. */
    bool ComesNear(const AActor& Actor, const FBox& Region, FFrameTime First, FFrameTime Last, bool bStands) const;

    /** Part as the sequence plays it: its own transform sections (its actor's, for a root) on what it hangs on, and what
     *  that hangs on, up to the top. bOutMoves: whether any of them has a section. */
    McpAutoEdit::FPoseTrack TrackOf(const USceneComponent& Part, bool& bOutMoves) const;

private:
    TArray<AActor*> Actors;
    TMap<const USceneComponent*, TArray<UMovieScene3DTransformSection*>> Sections;
    FFrameTime Step; // one display frame
};
} // namespace McpCameraPath
