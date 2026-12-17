// Copyright (c) 2025 EngineWire Contributors
//
// auto_edit's view of the sequence (McpAutoEditPose.h): where a bound actor stands at a time as the sequence plays it
// (its transform track's channels evaluated there, carried by the actor it hangs on), else where it stands in the level.

#include "Domains/Sequence/Planner/McpAutoEditPose.h"

#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/SceneComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"

namespace McpAutoEdit
{
FPoseTrack TrackOf(ULevelSequence& Sequence, AActor& Actor)
{
    FPoseTrack Out;
    Out.Actor = &Actor;
    Out.Rest = Actor.GetActorTransform();
    // A transform track keys the root's place on what it is attached to; the parent's own track moves that.
    const USceneComponent* Root = Actor.GetRootComponent();
    const USceneComponent* Holder = Root ? Root->GetAttachParent() : nullptr;
    AActor* Parent = Holder ? Holder->GetOwner() : nullptr;
    if (Parent && Parent != &Actor)
    {
        Out.Local = Root->GetRelativeTransform();
        Out.Mount = Holder->GetSocketTransform(Root->GetAttachSocketName()).GetRelativeTransform(Parent->GetActorTransform());
        Out.bAbsoluteLocation = Root->IsUsingAbsoluteLocation();
        Out.bAbsoluteRotation = Root->IsUsingAbsoluteRotation();
        Out.bAbsoluteScale = Root->IsUsingAbsoluteScale();
        Out.Parent = MakeShared<FPoseTrack>(TrackOf(Sequence, *Parent));
    }
    const FGuid Binding = McpSequenceCinematics::FindExistingBinding(&Sequence, &Actor, Actor.GetWorld());
    UMovieScene* MovieScene = Sequence.GetMovieScene();
    const UMovieScene3DTransformTrack* Track = Binding.IsValid() && MovieScene ? MovieScene->FindTrack<UMovieScene3DTransformTrack>(Binding) : nullptr;
    if (Track && !Track->IsEvalDisabled())
    {
        for (UMovieSceneSection* Section : Track->GetAllSections())
        {
            if (UMovieScene3DTransformSection* Transform = Cast<UMovieScene3DTransformSection>(Section))
            {
                Out.Sections.Add(Transform);
            }
        }
    }
    return Out;
}

// The pose at Time: the first active section holding Time gives each channel it can evaluate (location, rotation, scale
// in the writer's order); the rest come from the level. A section switched off in Sequencer plays nothing.
FTransform PoseAt(const FPoseTrack& Track, FFrameTime Time)
{
    const FTransform& Own = Track.Parent ? Track.Local : Track.Rest;
    FVector Location = Own.GetLocation(), Scale = Own.GetScale3D();
    FRotator Rotation = Own.Rotator();
    for (UMovieScene3DTransformSection* Section : Track.Sections)
    {
        if (!Section || !Section->IsActive() || !Section->GetRange().Contains(Time.FrameNumber))
        {
            continue;
        }
        TArrayView<FMovieSceneDoubleChannel*> Channels = Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
        double* const Targets[9] = {&Location.X, &Location.Y, &Location.Z, &Rotation.Roll, &Rotation.Pitch, &Rotation.Yaw, &Scale.X, &Scale.Y, &Scale.Z};
        for (int32 Index = 0; Index < 9 && Index < Channels.Num(); ++Index)
        {
            double Value = 0.0;
            if (Channels[Index] && Channels[Index]->Evaluate(Time, Value))
            {
                *Targets[Index] = Value;
            }
        }
        break;
    }
    const FTransform Pose(Rotation, Location, Scale);
    if (!Track.Parent)
    {
        return Pose;
    }
    FTransform World = Pose * Track.Mount * PoseAt(*Track.Parent, Time);
    if (Track.bAbsoluteLocation)
    {
        World.CopyTranslation(Pose);
    }
    if (Track.bAbsoluteRotation)
    {
        World.CopyRotation(Pose);
    }
    if (Track.bAbsoluteScale)
    {
        World.CopyScale3D(Pose);
    }
    return World;
}

bool KeyedFloatAt(ULevelSequence& Sequence, AActor& Actor, FName Property, FFrameTime Time, double& OutValue)
{
    UMovieScene* MovieScene = Sequence.GetMovieScene();
    const FGuid Binding = McpSequenceCinematics::FindExistingBinding(&Sequence, &Actor, Actor.GetWorld());
    if (!MovieScene || !Binding.IsValid())
    {
        return false;
    }
    for (const FMovieSceneBinding& Bound : AsConst(*MovieScene).GetBindings())
    {
        const FMovieScenePossessable* Possessable = MovieScene->FindPossessable(Bound.GetObjectGuid());
        if (Bound.GetObjectGuid() != Binding && !(Possessable && Possessable->GetParent() == Binding))
        {
            continue; // neither the actor nor one of its components
        }
        for (const UMovieSceneTrack* Track : Bound.GetTracks())
        {
            const UMovieSceneFloatTrack* Float = Track && !Track->IsEvalDisabled() ? Cast<UMovieSceneFloatTrack>(Track) : nullptr;
            for (const UMovieSceneSection* Section : Float && Float->GetPropertyName() == Property ? Float->GetAllSections() : TArray<UMovieSceneSection*>())
            {
                const FMovieSceneFloatChannel* Channel = Section && Section->IsActive() && Section->GetRange().Contains(Time.FrameNumber)
                                                             ? Section->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0) : nullptr;
                float Value = 0.f;
                if (Channel && Channel->Evaluate(Time, Value))
                {
                    OutValue = Value;
                    return true;
                }
            }
        }
    }
    return false;
}
} // namespace McpAutoEdit
