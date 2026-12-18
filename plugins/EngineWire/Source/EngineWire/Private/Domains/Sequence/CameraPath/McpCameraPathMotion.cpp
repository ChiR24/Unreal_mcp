// Copyright (c) 2025 EngineWire Contributors
//
// The camera path's level as the sequence moves it (McpCameraPathScene.h): every actor the sequence keys a transform for,
// and everything hanging below one, is left out of the level's queries (the editor has it where it stands, not where it
// plays) and judged where the sequence has it at the moment judged. A point near it is carried into where it stands in
// the level, so its rendered surface (the spatial core's winding numbers and nearest distances) and its collision (a
// sphere of the clearance, the sight lines) are measured in place, in the same terms as the still level's. What the
// sequence changes otherwise near the path (spawns, shows or hides, or moves a part of on its own) is not played here,
// and is named as not measured.
#include "Domains/Sequence/CameraPath/McpCameraPathScene.h"

#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include MCP_HIT_RESULT_HEADER
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "MovieSceneSpawnable.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneVisibilityTrack.h"
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#endif

namespace McpCameraPath
{
namespace
{
constexpr int32 MaxMovedMeshes = 32;

// Where Location stands to a moved actor at Pose, carried to the place the actor stands in the level.
FVector Carried(const FTransform& Rest, const FTransform& Pose, const FVector& Location)
{
    return Rest.TransformPosition(Pose.InverseTransformPosition(Location));
}

// How much shorter a length in the level's place is than in the played one: at most 1 unless the sequence keys a scale.
double Shrink(const FTransform& Rest, const FTransform& Pose)
{
    return FMath::Max(Pose.GetMinimumAxisScale(), 1e-3) / FMath::Max(Rest.GetMaximumAxisScale(), 1e-3);
}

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

// The actors the sequence changes in a way not played here, and what hangs below them: one it spawns, one it shows or
// hides (a visibility track on it or a part of it), and one a part of which it moves on its own (a transform track on a
// component's binding). Its own transform track is played (FindMoved).
TArray<AActor*> ChangedUnplayed(ULevelSequence& Sequence, UWorld& World)
{
    UMovieScene& Movie = *Sequence.GetMovieScene();
    const TRange<FFrameNumber> Playback = Movie.GetPlaybackRange();
    TArray<AActor*> Out;
    for (const FMovieSceneBinding& Bound : AsConst(Movie).GetBindings())
    {
        const FMovieScenePossessable* Possessable = Movie.FindPossessable(Bound.GetObjectGuid());
        const bool bPart = Possessable && Possessable->GetParent().IsValid();
        bool bChanges = Movie.FindSpawnable(Bound.GetObjectGuid()) != nullptr;
        for (const UMovieSceneTrack* Track : Bound.GetTracks())
        {
            bChanges |= Track && (Track->IsA<UMovieSceneVisibilityTrack>() || (bPart && Track->IsA<UMovieScene3DTransformTrack>())) && PlaysIn(Track, Playback);
        }
        TArray<UObject*, TInlineAllocator<1>> Objects;
        if (bChanges)
        {
            McpSequenceCinematics::LocateBindingObjects(&Sequence, Bound.GetObjectGuid(), &World, Objects);
        }
        for (UObject* Object : Objects)
        {
            const UActorComponent* Part = Cast<UActorComponent>(Object);
            if (AActor* Actor = Part ? Part->GetOwner() : Cast<AActor>(Object))
            {
                Out.AddUnique(Actor);
            }
        }
    }
    for (int32 Index = 0; Index < Out.Num(); ++Index)
    {
        TArray<AActor*> Below;
        Out[Index]->GetAttachedActors(Below);
        for (AActor* Child : Below)
        {
            Out.AddUnique(Child);
        }
    }
    return Out;
}

// The box of Actor's mesh parts that may draw in game, shown now or not (a sequence may show what the editor hides).
FBox MeshBounds(const AActor& Actor)
{
    FBox Box(ForceInit);
    TInlineComponentArray<UMeshComponent*> Parts(&Actor);
    for (const UMeshComponent* Part : Parts)
    {
        if (Part->IsRegistered() && !Part->IsEditorOnly())
        {
            Box += Part->Bounds.GetBox();
        }
    }
    return Box;
}
} // namespace

void FScene::FindMoved()
{
    TArray<AActor*> Found;
    for (const FMovieSceneBinding& Binding : AsConst(*Sequence.GetMovieScene()).GetBindings())
    {
        TArray<UObject*, TInlineAllocator<1>> Objects;
        McpSequenceCinematics::LocateBindingObjects(&Sequence, Binding.GetObjectGuid(), &World, Objects);
        AActor* Actor = Objects.Num() > 0 ? Cast<AActor>(Objects[0]) : nullptr;
        if (Actor && McpAutoEdit::TrackOf(Sequence, *Actor).Sections.Num() > 0)
        {
            Found.AddUnique(Actor);
        }
    }
    for (int32 Index = 0; Index < Found.Num(); ++Index) // what hangs below a moved actor moves with it
    {
        TArray<AActor*> Below;
        Found[Index]->GetAttachedActors(Below);
        for (AActor* Child : Below)
        {
            Found.AddUnique(Child);
        }
    }
    for (AActor* Actor : Found)
    {
        if (Skipped.Contains(Actor))
        {
            continue;
        }
        FMoved& Moving = Moved.AddDefaulted_GetRef();
        Moving.Actor = Actor;
        Moving.Track = McpAutoEdit::TrackOf(Sequence, *Actor);
        Moving.Rest = Actor->GetActorTransform();
        Params.AddIgnoredActor(Actor);
        Skipped.Add(Actor);
    }
}

void FScene::MeasureMoved(const FBox& Region, TArray<FString>& OutWhy)
{
    // Every display frame of the playback range: where each moved actor's drawn box goes.
    const UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Display = Movie->GetDisplayRate(), Ticks = Movie->GetTickResolution();
    const FFrameTime Step = FFrameRate::TransformTime(FFrameTime(FFrameNumber(1)), Display, Ticks);
    TArray<FString> Unmeasured, Beyond;
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    int32 Built = 0;
#endif
    for (int32 Index = Moved.Num() - 1; Index >= 0; --Index)
    {
        FMoved& Moving = Moved[Index];
        const FBox Drawn = McpPlacement::DrawnBounds(*Moving.Actor);
        bool bNear = false;
        for (FFrameTime Time = FFrameTime(Start); !bNear && Drawn.IsValid && Time <= Last; Time += Step)
        {
            bNear = Drawn.TransformBy(Moving.Rest.Inverse() * McpAutoEdit::PoseAt(Moving.Track, Time)).Intersect(Region);
        }
        if (!bNear)
        {
            Moved.RemoveAt(Index); // it never comes near the path: nothing of it is judged
            continue;
        }
        TInlineComponentArray<UPrimitiveComponent*> Parts(Moving.Actor);
        for (UPrimitiveComponent* Part : Parts)
        {
            const bool bQueried = Part->IsQueryCollisionEnabled();
            if (bQueried && Part->GetCollisionResponseToChannel(ECC_Camera) != ECR_Ignore)
            {
                Moving.Solid.Add(Part);
            }
            if (bQueried && Part->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block)
            {
                Moving.Sight.Add(Part);
            }
        }
        if (!ReadsSurface(*Moving.Actor, Unmeasured)) // a drawn mesh part the read skips and the queries miss is named
        {
            continue;
        }
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
        FString Error;
        TUniquePtr<FMcpContainment> Mesh = MakeUnique<FMcpContainment>();
        const bool bRoom = Built < MaxMovedMeshes;
        if (bRoom && Mesh->Build(Moving.Actor, Error))
        {
            Moving.Mesh = MoveTemp(Mesh);
            ++Built;
        }
        else if (!bRoom)
        {
            Beyond.Add(Moving.Actor->GetActorLabel());
        }
        else if (!Error.IsEmpty()) // no error: its meshes hold no triangle, so there is nothing drawn to keep clear of
        {
            Unmeasured.AddUnique(FString::Printf(TEXT("%s (%s)"), *Moving.Actor->GetActorLabel(), *Error));
        }
#endif
    }
    TArray<FString> Changing;
    for (AActor* Actor : ChangedUnplayed(Sequence, World))
    {
        const bool bMovedNear = Moved.ContainsByPredicate([Actor](const FMoved& Moving) { return Moving.Actor == Actor; });
        const FBox Box = bMovedNear || Skipped.Contains(Actor) ? FBox(ForceInit) : MeshBounds(*Actor); // a subject, or left out
        if (bMovedNear || (Box.IsValid && Box.Intersect(Region)))
        {
            Changing.Add(Actor->GetActorLabel());
        }
    }
    if (Changing.Num() > 0)
    {
        OutWhy.Add(FString::Printf(TEXT("the sequence spawns, shows or hides, or moves a part of %s near the path, which the check does not "
                                        "play"), *FString::Join(Changing, TEXT(", "))));
    }
    if (Unmeasured.Num() > 0)
    {
        OutWhy.Add(FString::Printf(TEXT("the sequence moves %s near the path, and what it draws there is not all measured"), *FString::Join(Unmeasured, TEXT(", "))));
    }
    if (Beyond.Num() > 0)
    {
        OutWhy.Add(FString::Printf(TEXT("only %d of the meshes the sequence moves near the path were measured, not %s"), MaxMovedMeshes, *FString::Join(Beyond, TEXT(", "))));
    }
}

FScene::FPoses FScene::PosesAt(FFrameTime Time) const
{
    FPoses Out;
    for (const FMoved& Moving : Moved)
    {
        Out.Add(McpAutoEdit::PoseAt(Moving.Track, Time));
    }
    return Out;
}

double FScene::MovedClearance(const FVector& Location, const FPoses& Poses) const
{
    double Nearest = TNumericLimits<double>::Max();
    for (int32 Index = 0; Index < Moved.Num(); ++Index)
    {
        const FMoved& Moving = Moved[Index];
        const FVector At = Carried(Moving.Rest, Poses[Index], Location);
        const double Ratio = Shrink(Moving.Rest, Poses[Index]);
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
        if (Moving.Mesh && Moving.Mesh->Bounds().ExpandBy(Limits.Clearance * 4.0 / Ratio).IsInside(At))
        {
            const double Distance = Moving.Mesh->Distance(At) * Ratio;
            Nearest = FMath::Min(Nearest, Moving.Mesh->Inside(At, 0.75) ? -Distance : Distance);
        }
#endif
        for (const UPrimitiveComponent* Part : Moving.Solid)
        {
            if (Nearest > 0.0 && Part->OverlapComponent(At, FQuat::Identity, FCollisionShape::MakeSphere(static_cast<float>(Limits.Clearance / Ratio))))
            {
                Nearest = FMath::Min(Nearest, Limits.Clearance * 0.5);
            }
        }
    }
    return Nearest;
}

bool FScene::MovedBlocks(const FVector& From, const FVector& To, const FPoses& Poses) const
{
    for (int32 Index = 0; Index < Moved.Num(); ++Index)
    {
        const FMoved& Moving = Moved[Index];
        const FVector A = Carried(Moving.Rest, Poses[Index], From), B = Carried(Moving.Rest, Poses[Index], To);
        for (UPrimitiveComponent* Part : Moving.Sight)
        {
            FHitResult Hit;
            if (Part->LineTraceComponent(Hit, A, B, Params))
            {
                return true;
            }
        }
    }
    return false;
}
} // namespace McpCameraPath
