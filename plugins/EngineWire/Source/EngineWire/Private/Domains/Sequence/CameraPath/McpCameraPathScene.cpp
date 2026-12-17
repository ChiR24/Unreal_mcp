// Copyright (c) 2025 EngineWire Contributors
//
// The camera path's level (McpCameraPathScene.h).
#include "Domains/Sequence/CameraPath/McpCameraPathScene.h"

#include "CineCameraComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Engine/StaticMeshActor.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Components/DynamicMeshComponent.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#endif

namespace McpCameraPath
{
namespace
{
constexpr int32 MaxClearanceMeshes = 96;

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

bool ReadsSurface(const AActor& Actor, TArray<FString>& OutUnmeasured)
{
    TInlineComponentArray<UMeshComponent*> Parts(&Actor);
    // The read takes each static mesh as modelled: one a spline bends would put a surface where none is drawn.
    const bool bBent = Parts.ContainsByPredicate([](const UMeshComponent* Part) { return Part->IsA<USplineMeshComponent>(); });
    bool bRead = false;
    for (const UMeshComponent* Part : Parts)
    {
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
        const bool bMesh = !bBent && (Part->IsA<UStaticMeshComponent>() || Part->IsA<UDynamicMeshComponent>());
#else
        const bool bMesh = !bBent && Part->IsA<UStaticMeshComponent>();
#endif
        bRead |= bMesh;
        if (!bMesh && McpPlacement::IsDrawnPart(Part) && !(Part->IsQueryCollisionEnabled() && Part->GetCollisionResponseToChannel(ECC_Camera) != ECR_Ignore))
        {
            OutUnmeasured.AddUnique(FString::Printf(TEXT("%s (%s)"), *Actor.GetActorLabel(), *Part->GetClass()->GetName()));
        }
    }
    return bRead;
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
    FindMoved();
}

FScene::~FScene() = default;

int32 FScene::BuildClearance(const FBox& Region)
{
    TArray<FString> Why;
    MeasureMoved(Region, Why);
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    TArray<TPair<double, AActor*>> Near;
    TArray<FString> Undrawn; // drawn geometry neither read as a mesh nor solid to the sphere: nothing measures it
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        AActor* Actor = *It;
        // What is drawn, not what collides: a mesh with no collision is just what the sphere of the clearance misses.
        const FBox Bounds = Actor && !Skipped.Contains(Actor) ? McpPlacement::DrawnBounds(*Actor) : FBox(ForceInit);
        if (Bounds.IsValid && Bounds.Intersect(Region) && ReadsSurface(*Actor, Undrawn))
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
    if (Tried < Near.Num())
    {
        Why.Add(FString::Printf(TEXT("only the nearest %d of the %d meshes near the path were measured"), Tried, Near.Num()));
    }
    if (Unread.Num() > 0)
    {
        Why.Add(FString::Printf(TEXT("%d mesh(es) near the path could not be read: %s"), Unread.Num(), *FString::Join(Unread, TEXT(", "))));
    }
    if (Undrawn.Num() > 0)
    {
        Why.Add(FString::Printf(TEXT("drawn near the path without collision and not read as a static or dynamic mesh (one a spline bends is "
                                     "not read), so not measured: %s"), *FString::Join(Undrawn, TEXT(", "))));
    }
    NotMeasured = FString::Join(Why, TEXT("; "));
    return Meshes.Num();
#else
    Why.Insert(TEXT("this build has no Geometry Script plugin, so the rendered surfaces of meshes without collision are not measured"), 0);
    NotMeasured = FString::Join(Why, TEXT("; "));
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

double FScene::Clearance(const FVector& Location, FFrameTime Time, const FPoses& Poses) const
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
    return FMath::Min(Nearest, MovedClearance(Location, Poses));
}

double FScene::Hidden(const FVector& Camera, int32 Subject, FFrameTime Time, const FPoses& Poses) const
{
    const FBox Other = Coverage.BoxAt(1 - Subject, Time);
    int32 Blocked = 0;
    for (const FVector& Point : McpCoverage::SightPoints(Camera, Coverage.BoxAt(Subject, Time)))
    {
        FHitResult Hit;
        const bool bByOther = FMath::LineBoxIntersection(Other, Camera, Point, Point - Camera);
        Blocked += bByOther || World.LineTraceSingleByChannel(Hit, Camera, Point, ECC_Visibility, Params) || MovedBlocks(Camera, Point, Poses) ? 1 : 0;
    }
    return Blocked / 9.0;
}

FVerdict FScene::Judge(const FVector& Location, const FQuat& Rotation, const McpFrameShot::FLens& Lens, FFrameTime Time, FFrameTime SceneTime) const
{
    FVerdict Out;
    const FPoses Poses = PosesAt(SceneTime);
    Out.Clearance = Clearance(Location, Time, Poses);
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
        const double Share = Hidden(Location, S, Time, Poses);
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
