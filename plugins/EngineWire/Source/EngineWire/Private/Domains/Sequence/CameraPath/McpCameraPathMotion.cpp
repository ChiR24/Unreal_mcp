// Copyright (c) 2025 EngineWire Contributors
//
// Whether a sequence moves an obstacle, for the camera path's static clearance proof (McpCameraPathMotion.h).
#include "Domains/Sequence/CameraPath/McpCameraPathMotion.h"

#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "MovieSceneSpawnable.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneVisibilityTrack.h"

namespace McpCameraPath
{
namespace
{
// Whether Bound is the actor's own binding or a component binding beneath it. Component possessables can nest, so the
// parent chain is followed rather than only the first parent.
bool BindingIsUnderActor(const UMovieScene& MovieScene, const FMovieSceneBinding& Bound, const FGuid& ActorBinding)
{
    if (Bound.GetObjectGuid() == ActorBinding)
    {
        return true;
    }
    const FMovieScenePossessable* Possessable = MovieScene.FindPossessable(Bound.GetObjectGuid());
    FGuid Parent = Possessable ? Possessable->GetParent() : FGuid();
    for (int32 Depth = 0; Parent.IsValid() && Depth < 16; ++Depth)
    {
        if (Parent == ActorBinding)
        {
            return true;
        }
        const FMovieScenePossessable* ParentPossessable = MovieScene.FindPossessable(Parent);
        Parent = ParentPossessable ? ParentPossessable->GetParent() : FGuid();
    }
    return false;
}

bool ActiveInPlayback(const UMovieSceneTrack* Track, const TRange<FFrameNumber>& Playback)
{
    if (!Track || Track->IsEvalDisabled())
    {
        return false;
    }
    for (const UMovieSceneSection* Section : Track->GetAllSections())
    {
        if (Section && Section->IsActive() && !TRange<FFrameNumber>::Intersection(Section->GetRange(), Playback).IsEmpty())
        {
            return true;
        }
    }
    return false;
}

bool BindingChangesGeometryInPlayback(const FMovieSceneBinding& Bound, const TRange<FFrameNumber>& Playback)
{
    for (const UMovieSceneTrack* Track : Bound.GetTracks())
    {
        if (!Track)
        {
            continue;
        }
        // A transform moves the surface; visibility decides whether it is part of the frame at all. Both make the
        // editor's static geometry the wrong proof, whatever the track holds at its first frame.
        if ((Track->IsA<UMovieScene3DTransformTrack>() || Track->IsA<UMovieSceneVisibilityTrack>()) && ActiveInPlayback(Track, Playback))
        {
            return true;
        }
    }
    return false;
}

// Whether the actor or one of its bound components has an active geometry-changing section overlapping playback.
bool OwnBindingMoves(ULevelSequence& Sequence, AActor& Actor, const TRange<FFrameNumber>& Playback)
{
    UMovieScene* MovieScene = Sequence.GetMovieScene();
    const FGuid ActorBinding = McpSequenceCinematics::FindExistingBinding(&Sequence, &Actor, Actor.GetWorld());
    if (!MovieScene || !ActorBinding.IsValid())
    {
        return false;
    }
    if (MovieScene->FindSpawnable(ActorBinding))
    {
        return true; // a spawnable is not the level's static geometry: the sequence decides when it exists
    }
    for (const FMovieSceneBinding& Bound : AsConst(*MovieScene).GetBindings())
    {
        if (BindingIsUnderActor(*MovieScene, Bound, ActorBinding) && BindingChangesGeometryInPlayback(Bound, Playback))
        {
            return true;
        }
    }
    return false;
}
} // namespace

bool SequenceMovesActor(ULevelSequence& Sequence, AActor& Actor)
{
    UMovieScene* MovieScene = Sequence.GetMovieScene();
    if (!MovieScene)
    {
        return false;
    }
    const TRange<FFrameNumber> Playback = MovieScene->GetPlaybackRange();
    const McpAutoEdit::FPoseTrack Pose = McpAutoEdit::TrackOf(Sequence, Actor);
    for (const McpAutoEdit::FPoseTrack* At = &Pose; At; At = At->Parent.Get())
    {
        if (At->Actor && OwnBindingMoves(Sequence, *At->Actor, Playback))
        {
            return true;
        }
    }
    return false;
}
} // namespace McpCameraPath
