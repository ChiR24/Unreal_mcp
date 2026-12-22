// Copyright (c) 2025 EngineWire Contributors
//
// What the sequence changes near the camera path that the check does not play (McpCameraPathParts.h): which actors, and
// whether a drawn part of one comes near. A part is judged where it stands and wherever the sequence takes it, so one
// that stands clear of the path in the editor and plays across it is found.
#include "Domains/Sequence/CameraPath/McpCameraPathParts.h"

#include "Components/MeshComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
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
// Whether Track plays a section within Playback.
bool PlaysIn(const UMovieSceneTrack* Track, const TRange<FFrameNumber>& Playback)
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

using FObjects = TArray<UObject*, TInlineAllocator<1>>;

// What a binding stands for in World. A part's is found on the actor its parent binding stands for, as the engine binds
// it: looked for in the world, it is never found.
FObjects ObjectsOf(ULevelSequence& Sequence, UWorld& World, const FMovieScenePossessable* Possessable, const FGuid& Guid)
{
    FObjects Out;
    if (!Possessable || !Possessable->GetParent().IsValid())
    {
        McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, &World, Out);
        return Out;
    }
    FObjects Holders;
    McpSequenceCinematics::LocateBindingObjects(&Sequence, Possessable->GetParent(), &World, Holders);
    for (UObject* Holder : Holders)
    {
        FObjects Parts;
        McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, Holder, Parts);
        Out.Append(Parts);
    }
    return Out;
}
} // namespace

FPlayedParts::FPlayedParts(ULevelSequence& Sequence, UWorld& World)
{
    UMovieScene& Movie = *Sequence.GetMovieScene();
    Step = FFrameRate::TransformTime(FFrameTime(FFrameNumber(1)), Movie.GetDisplayRate(), Movie.GetTickResolution());
    const TRange<FFrameNumber> Playback = Movie.GetPlaybackRange();
    for (const FMovieSceneBinding& Bound : AsConst(Movie).GetBindings())
    {
        const FMovieScenePossessable* Possessable = Movie.FindPossessable(Bound.GetObjectGuid());
        const bool bPart = Possessable && Possessable->GetParent().IsValid();
        bool bChanges = Movie.FindSpawnable(Bound.GetObjectGuid()) != nullptr;
        TArray<UMovieScene3DTransformSection*> Moves;
        for (const UMovieSceneTrack* Track : Bound.GetTracks())
        {
            if (!PlaysIn(Track, Playback))
            {
                continue;
            }
            const bool bTransform = Track->IsA<UMovieScene3DTransformTrack>();
            bChanges |= Track->IsA<UMovieSceneVisibilityTrack>() || (bPart && bTransform);
            for (UMovieSceneSection* Section : bTransform ? Track->GetAllSections() : TArray<UMovieSceneSection*>())
            {
                if (UMovieScene3DTransformSection* Transform = Cast<UMovieScene3DTransformSection>(Section))
                {
                    Moves.Add(Transform);
                }
            }
        }
        const bool bPlays = bChanges || Moves.Num() > 0;
        for (UObject* Object : bPlays ? ObjectsOf(Sequence, World, Possessable, Bound.GetObjectGuid()) : FObjects())
        {
            UActorComponent* Component = Cast<UActorComponent>(Object);
            AActor* Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
            const USceneComponent* Part = Component ? Cast<USceneComponent>(Component) : (Actor ? Actor->GetRootComponent() : nullptr);
            if (Actor && bChanges)
            {
                Actors.AddUnique(Actor);
            }
            if (Part && Moves.Num() > 0)
            {
                Sections.FindOrAdd(Part).Append(Moves);
            }
        }
    }
    for (int32 Index = 0; Index < Actors.Num(); ++Index)
    {
        TArray<AActor*> Below;
        Actors[Index]->GetAttachedActors(Below);
        for (AActor* Child : Below)
        {
            Actors.AddUnique(Child);
        }
    }
}

McpAutoEdit::FPoseTrack FPlayedParts::TrackOf(const USceneComponent& Part, bool& bOutMoves) const
{
    McpAutoEdit::FPoseTrack Out;
    Out.Actor = Part.GetOwner();
    Out.Rest = Part.GetComponentTransform();
    bOutMoves = false;
    if (const USceneComponent* Holder = Part.GetAttachParent())
    {
        Out.Local = Part.GetRelativeTransform();
        Out.Mount = Holder->GetSocketTransform(Part.GetAttachSocketName(), RTS_Component);
        Out.Parent = MakeShared<McpAutoEdit::FPoseTrack>(TrackOf(*Holder, bOutMoves));
        Out.bAbsoluteLocation = Part.IsUsingAbsoluteLocation();
        Out.bAbsoluteRotation = Part.IsUsingAbsoluteRotation();
        Out.bAbsoluteScale = Part.IsUsingAbsoluteScale();
    }
    if (const TArray<UMovieScene3DTransformSection*>* Own = Sections.Find(&Part))
    {
        Out.Sections = *Own;
        bOutMoves = true;
    }
    return Out;
}

bool FPlayedParts::ComesNear(const AActor& Actor, const FBox& Region, FFrameTime First, FFrameTime Last, bool bStands) const
{
    TInlineComponentArray<UMeshComponent*> Parts(&Actor);
    for (const UMeshComponent* Part : Parts)
    {
        if (!Part->IsRegistered() || Part->IsEditorOnly()) // hidden now or not: a sequence may show what the editor hides
        {
            continue;
        }
        bool bMoves = false;
        const McpAutoEdit::FPoseTrack Track = TrackOf(*Part, bMoves);
        if ((bStands || !bMoves) && Part->Bounds.GetBox().Intersect(Region))
        {
            return true;
        }
        for (FFrameTime Time = First; bMoves && Time <= Last; Time += Step)
        {
            if (Part->CalcBounds(McpAutoEdit::PoseAt(Track, Time)).GetBox().Intersect(Region))
            {
                return true;
            }
        }
    }
    return false;
}
} // namespace McpCameraPath
