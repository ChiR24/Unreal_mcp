// Copyright (c) 2025 EngineWire Contributors
//
// The camera path's level (McpCameraPathScene.h).
#include "Domains/Sequence/CameraPath/McpCameraPathScene.h"

#include "CineCameraComponent.h"
#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Components/DynamicMeshComponent.h"
#endif

namespace McpCameraPath
{
namespace
{
constexpr int32 MaxClearanceMeshes = 96;

// Whether the sequence keys the actor's transform inside playback. Such an actor cannot be left in the proof as its
// editor pose: the clearance mesh is baked once and the physics scene used for sight lines does not play the sequence.
bool SequenceMovesActor(ULevelSequence& Sequence, AActor& Actor, UWorld& World)
{
    UMovieScene* Movie = Sequence.GetMovieScene();
    const FGuid Binding = McpSequenceCinematics::FindExistingBinding(&Sequence, &Actor, &World);
    const UMovieScene3DTransformTrack* Track = Binding.IsValid() && Movie ? Movie->FindTrack<UMovieScene3DTransformTrack>(Binding) : nullptr;
    if (!Track || Track->IsEvalDisabled())
    {
        return false;
    }
    const TRange<FFrameNumber> Playback = Movie->GetPlaybackRange();
    for (UMovieSceneSection* Section : Track->GetAllSections())
    {
        if (Section && Section->IsActive() && !TRange<FFrameNumber>::Intersection(Section->GetRange(), Playback).IsEmpty())
        {
            return true;
        }
    }
    return false;
}

// A visible mesh the clearance reader cannot turn into the triangles it draws (a skeletal or procedural mesh, for
// instance, or a spline-deformed static mesh). Decals and invisible helper primitives are not solid obstacles.
bool HasUnsupportedRenderedMesh(const AActor& Actor) {
    TInlineComponentArray<UPrimitiveComponent*> Components(&Actor);
    for (const UPrimitiveComponent* Component : Components)
    {
        if (!Component || !Component->IsRegistered() || !Component->IsVisible() || Component->bHiddenInGame) continue;
        if (Cast<USplineMeshComponent>(Component)) return true; // its static mesh is drawn spline-deformed, which ReadActor does not reproduce
        const bool bReadable = Cast<UStaticMeshComponent>(Component) != nullptr
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
                               || Cast<UDynamicMeshComponent>(Component) != nullptr
#endif
            ;
        if (!bReadable && Cast<UMeshComponent>(Component)) return true;
    }
    return false;
}

// The distance from Point to Box, negative inside (by the deepest axis).
double BoxDistance(const FBox& Box, const FVector& Point)
{
    const FVector Outside = (Box.Min - Point).ComponentMax(Point - Box.Max).ComponentMax(FVector::ZeroVector);
    if (!Outside.IsNearlyZero())
    {
        return Outside.Size();
    }
    const FVector In = (Point - Box.Min).ComponentMin(Box.Max - Point);
    return -FMath::Min3(In.X, In.Y, In.Z);
}
} // namespace

McpFrameShot::FLens CineLens(double FocalLength, const AActor* Camera)
{
    const UCineCameraComponent* Cine = Camera ? Camera->FindComponentByClass<UCineCameraComponent>() : nullptr;
    const FCameraFilmbackSettings& Filmback = Cine ? Cine->Filmback : GetDefault<UCineCameraComponent>()->Filmback;
    McpFrameShot::FLens Lens;
    const double Focal = FMath::Max(FocalLength, 1.0);
    Lens.TanHalfH = Filmback.SensorWidth / (2.0 * Focal);
    Lens.TanHalfV = Filmback.SensorHeight / (2.0 * Focal);
    return Lens;
}

FScene::FScene(UWorld& InWorld, ULevelSequence& InSequence, AActor& A, AActor& B, const TArray<AActor*>& Ignored, const FLimits& InLimits)
    : Limits(InLimits), World(InWorld), Sequence(InSequence), Params(SCENE_QUERY_STAT(McpCameraPathSight), true)
{
    McpCoverage::BuildScene(World, Sequence, {&A, &B}, Coverage);
    const UMovieScene* Movie = Sequence.GetMovieScene();
    Start = Movie->GetPlaybackRange().GetLowerBoundValue();
    // The last display frame inside the playback range: its end is exclusive, and a track evaluated there gives nothing.
    Last = FFrameTime(Movie->GetPlaybackRange().GetUpperBoundValue()) -
           FFrameRate::TransformTime(FFrameTime(FFrameNumber(1)), Movie->GetDisplayRate(), Movie->GetTickResolution());
    for (AActor* Subject : {&A, &B})
    {
        TArray<AActor*> Attached;
        Subject->GetAttachedActors(Attached);
        Attached.Add(Subject);
        for (AActor* Actor : Attached)
        {
            Params.AddIgnoredActor(Actor);
            Skipped.Add(Actor);
        }
    }
    for (AActor* Actor : Ignored)
    {
        Params.AddIgnoredActor(Actor);
        Skipped.Add(Actor);
    }
}

FScene::~FScene() = default;

int32 FScene::BuildClearance(const FBox& Region)
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    TArray<TPair<double, AActor*>> Near;
    TArray<FString> Animated, Unsupported;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        AActor* Actor = *It;
        const bool bReadableMesh = Actor && (Actor->FindComponentByClass<UStaticMeshComponent>() || Actor->FindComponentByClass<UDynamicMeshComponent>());
        const bool bUnsupported = Actor && HasUnsupportedRenderedMesh(*Actor);
        if (!Actor || Skipped.Contains(Actor) || (!bReadableMesh && !bUnsupported))
        {
            continue;
        }
        if (SequenceMovesActor(Sequence, *Actor, World))
        {
            Animated.Add(Actor->GetActorLabel());
            continue;
        }
        if (bUnsupported)
        {
            Unsupported.Add(Actor->GetActorLabel());
            continue;
        }
        // What is drawn, not what collides: a mesh with no collision is just what the sphere of the clearance misses.
        const FBox Bounds = McpPlacement::DrawnBounds(*Actor);
        if (Bounds.IsValid && Bounds.Intersect(Region))
        {
            Near.Add({FVector::DistSquared(Region.GetCenter(), Bounds.GetCenter()), Actor});
        }
    }
    Near.Sort([](const TPair<double, AActor*>& L, const TPair<double, AActor*>& R) { return L.Key < R.Key; });
    TArray<FString> Unread;
    int32 Tried = 0;
    for (; Tried < Near.Num() && Meshes.Num() < MaxClearanceMeshes; ++Tried)
    {
        TUniquePtr<FMcpContainment> Mesh = MakeUnique<FMcpContainment>();
        FString Error;
        if (Mesh->Build(Near[Tried].Value, Error))
        {
            Meshes.Add(MoveTemp(Mesh));
        }
        else if (!Error.IsEmpty()) // no error: its meshes hold no triangle, so there is nothing drawn to keep clear of
        {
            Unread.Add(FString::Printf(TEXT("%s (%s)"), *Near[Tried].Value->GetActorLabel(), *Error));
        }
    }
    TArray<FString> Why;
    if (Tried < Near.Num())
    {
        Why.Add(FString::Printf(TEXT("only the nearest %d of the %d meshes near the path were measured"), Tried, Near.Num()));
    }
    if (Unread.Num() > 0)
    {
        Why.Add(FString::Printf(TEXT("%d mesh(es) near the path could not be read: %s"), Unread.Num(), *FString::Join(Unread, TEXT(", "))));
    }
    if (Animated.Num() > 0)
    {
        Why.Add(FString::Printf(TEXT("%d mesh actor(s) move in the sequence, and moving obstacles are not part of the proof: %s"), Animated.Num(), *FString::Join(Animated, TEXT(", "))));
    }
    if (Unsupported.Num() > 0) Why.Add(FString::Printf(TEXT("%d visible collision actor(s) are not static or dynamic meshes, so their surfaces are not part of the proof: %s"), Unsupported.Num(), *FString::Join(Unsupported, TEXT(", "))));
    NotMeasured = FString::Join(Why, TEXT("; "));
    return Meshes.Num();
#else
    NotMeasured = TEXT("this build has no Geometry Script plugin, so the rendered surfaces of meshes without collision are not measured");
    return 0;
#endif
}

FFrameTime FScene::ClampToPlayback(FFrameTime Time) const
{
    const FFrameTime First(Start);
    return Time < First ? First : (Time > Last ? Last : Time);
}

FFrameTime FScene::TimeAt(double Seconds) const
{
    return ClampToPlayback(FFrameTime(Start) + Coverage.Ticks.AsFrameTime(Seconds));
}

double FScene::SecondsOf(FFrameTime Time) const
{
    return Coverage.Ticks.AsSeconds(Time - FFrameTime(Start));
}

void FScene::SubjectsAt(FFrameTime Time, FVector& OutA, FVector& OutB) const
{
    OutA = Coverage.BoxAt(0, Time).GetCenter();
    OutB = Coverage.BoxAt(1, Time).GetCenter();
}

double FScene::Clearance(const FVector& Location, FFrameTime Time) const
{
    double Nearest = TNumericLimits<double>::Max();
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    for (const TUniquePtr<FMcpContainment>& Mesh : Meshes)
    {
        if (Mesh->Bounds().ExpandBy(Limits.Clearance * 4.0).IsInside(Location))
        {
            const double Distance = Mesh->Distance(Location);
            // Inside a closed mesh the winding number is about 1; an open sheet (a floor plane) reads at most a half near
            // it, so only past 0.75 is the camera inside.
            Nearest = FMath::Min(Nearest, Mesh->Inside(Location, 0.75) ? -Distance : Distance);
        }
    }
#endif
    // What the meshes do not hold (landscape, brushes, anything with collision): a sphere of the clearance.
    if (Nearest > 0.0 && World.OverlapAnyTestByChannel(Location, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Limits.Clearance), Params))
    {
        Nearest = FMath::Min(Nearest, Limits.Clearance * 0.5);
    }
    for (int32 S = 0; S < 2; ++S)
    {
        Nearest = FMath::Min(Nearest, BoxDistance(Coverage.BoxAt(S, Time), Location));
    }
    return Nearest;
}

double FScene::Hidden(const FVector& Camera, int32 Subject, FFrameTime Time) const
{
    const FBox Box = Coverage.BoxAt(Subject, Time);
    const FBox Other = Coverage.BoxAt(1 - Subject, Time);
    const FVector Centre = Box.GetCenter(), Extent = Box.GetExtent();
    const FVector Facing = (Centre - Camera).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FMath::Abs(Facing.Z) > 0.99 ? FVector::ForwardVector : FVector::UpVector, Facing).GetSafeNormal();
    const FVector Rise = FVector::CrossProduct(Facing, Side);
    const auto Reach = [&Extent](const FVector& Axis) { return 0.6 * (FMath::Abs(Axis.X) * Extent.X + FMath::Abs(Axis.Y) * Extent.Y + FMath::Abs(Axis.Z) * Extent.Z); };
    int32 Blocked = 0;
    for (int32 Row = -1; Row <= 1; ++Row)
    {
        for (int32 Column = -1; Column <= 1; ++Column)
        {
            const FVector Point = Centre + Side * (Column * Reach(Side)) + Rise * (Row * Reach(Rise));
            FHitResult Hit;
            const bool bByOther = FMath::LineBoxIntersection(Other, Camera, Point, Point - Camera);
            Blocked += bByOther || World.LineTraceSingleByChannel(Hit, Camera, Point, ECC_Visibility, Params) ? 1 : 0;
        }
    }
    return Blocked / 9.0;
}

FVerdict FScene::Judge(const FVector& Location, const FQuat& Rotation, const McpFrameShot::FLens& Lens, FFrameTime Time) const
{
    FVerdict Out;
    Out.Clearance = Clearance(Location, Time);
    if (Out.Clearance < Limits.Clearance)
    {
        Out.bSafe = false;
        Out.Kind = TEXT("clip");
        Out.Detail = Out.Clearance < 0.0 ? FString::Printf(TEXT("the camera is %.0f cm inside geometry"), -Out.Clearance)
                                         : FString::Printf(TEXT("the camera is %.0f cm from geometry (%.0f kept)"), Out.Clearance, Limits.Clearance);
        return Out;
    }
    const FRotator Turned = Rotation.Rotator();
    for (int32 S = 0; S < 2; ++S)
    {
        FVector2D Screen;
        const FVector Centre = Coverage.BoxAt(S, Time).GetCenter();
        if (!McpFrameShot::Project(Centre, Location, Turned, Lens, Screen) || FMath::Abs(Screen.X) > Limits.Margin || FMath::Abs(Screen.Y) > Limits.Margin)
        {
            Out.bSafe = false;
            Out.Kind = TEXT("out_of_frame");
            Out.Detail = FString::Printf(TEXT("%s leaves the frame"), *Coverage.Subjects[S]->GetActorLabel());
            return Out;
        }
    }
    for (int32 S = 0; S < 2; ++S)
    {
        const double Share = Hidden(Location, S, Time);
        Out.Occluded = FMath::Max(Out.Occluded, Share);
        if (Share > Limits.MaxOccluded)
        {
            Out.bSafe = false;
            Out.Kind = TEXT("occluded");
            Out.Detail = FString::Printf(TEXT("%.0f%% of the sight lines to %s are blocked (%.0f%% allowed)"), Share * 100.0,
                                         *Coverage.Subjects[S]->GetActorLabel(), Limits.MaxOccluded * 100.0);
            return Out;
        }
    }
    return Out;
}
} // namespace McpCameraPath
