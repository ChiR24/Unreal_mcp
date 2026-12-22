// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage's sight lines in time (McpCoverageScene.h): the level's trace leaves out every actor the sequence moves
// (the editor has it where it stands, not where it plays), and each of their parts that stops a sight line is traced
// where the sequence has it at the moment judged, the line's ends carried into where the actor stands in the level.
#include "Domains/Sequence/Coverage/McpCoverageScene.h"

#include "Components/PrimitiveComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"

namespace McpCoverage
{
TArray<FVector, TInlineAllocator<9>> SightPoints(const FVector& Camera, const FBox& Box)
{
    const FVector Centre = Box.GetCenter(), Extent = Box.GetExtent();
    const FVector Facing = (Centre - Camera).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FMath::Abs(Facing.Z) > 0.99 ? FVector::ForwardVector : FVector::UpVector, Facing).GetSafeNormal();
    const FVector Rise = FVector::CrossProduct(Facing, Side);
    const auto Reach = [&Extent](const FVector& Axis) { return 0.6 * (FMath::Abs(Axis.X) * Extent.X + FMath::Abs(Axis.Y) * Extent.Y + FMath::Abs(Axis.Z) * Extent.Z); };
    TArray<FVector, TInlineAllocator<9>> Points;
    for (int32 Row = -1; Row <= 1; ++Row)
    {
        for (int32 Column = -1; Column <= 1; ++Column)
        {
            Points.Add(Centre + Side * (Column * Reach(Side)) + Rise * (Row * Reach(Rise)));
        }
    }
    return Points;
}

void FindMovedSight(UWorld& World, ULevelSequence& Sequence, FScene& Out)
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
        FMovedSight& Moving = Out.Moved.AddDefaulted_GetRef();
        for (int32 S = 0; S < Out.Subjects.Num(); ++S)
        {
            Moving.Subject = Actor == Out.Subjects[S] || Actor->IsAttachedTo(Out.Subjects[S]) ? S : Moving.Subject;
        }
        Moving.Track = McpAutoEdit::TrackOf(Sequence, *Actor);
        TInlineComponentArray<UPrimitiveComponent*> Parts(Actor);
        for (UPrimitiveComponent* Part : Parts)
        {
            if (Part->IsQueryCollisionEnabled() && Part->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block)
            {
                Moving.Parts.Add(Part);
            }
        }
        for (FCollisionQueryParams& Params : Out.Sight)
        {
            Params.AddIgnoredActor(Actor);
        }
    }
}

double FScene::HiddenAt(int32 Subject, const FVector& Camera, FFrameTime Time) const
{
    TArray<TPair<const FMovedSight*, FTransform>, TInlineAllocator<4>> Posed; // each moved actor as the sequence has it now
    for (const FMovedSight& Moving : Moved)
    {
        if (Moving.Subject != Subject && Moving.Parts.Num() > 0)
        {
            Posed.Add({&Moving, McpAutoEdit::PoseAt(Moving.Track, Time)});
        }
    }
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpCoverageMovedSight), true);
    int32 Blocked = 0;
    for (const FVector& Point : SightPoints(Camera, BoxAt(Subject, Time)))
    {
        FHitResult Hit;
        bool bBlocked = World->LineTraceSingleByChannel(Hit, Camera, Point, ECC_Visibility, Sight[Subject]);
        for (int32 Index = 0; !bBlocked && Index < Posed.Num(); ++Index)
        {
            // The line's ends where they stand to the actor as it plays, carried to where it stands in the level.
            const FTransform& Rest = Posed[Index].Key->Track.Rest;
            const FTransform& Pose = Posed[Index].Value;
            const FVector From = Rest.TransformPosition(Pose.InverseTransformPosition(Camera));
            const FVector To = Rest.TransformPosition(Pose.InverseTransformPosition(Point));
            for (int32 P = 0; !bBlocked && P < Posed[Index].Key->Parts.Num(); ++P)
            {
                bBlocked = Posed[Index].Key->Parts[P]->LineTraceComponent(Hit, From, To, Params);
            }
        }
        Blocked += bBlocked ? 1 : 0;
    }
    return Blocked / 9.0;
}
} // namespace McpCoverage
