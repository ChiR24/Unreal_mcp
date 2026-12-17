// Copyright (c) 2025 EngineWire Contributors
// compile_store_shots' views (McpStoreShotsViews.h).
#include "Domains/Inspect/Store/McpStoreShotsViews.h"

#include "CollisionQueryParams.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Domains/Inspect/Look/McpLookReply.h"
#include "Domains/Inspect/Store/McpStoreSpec.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Image/McpFlip.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpStoreShots::Views
{
bool ProjectTo(const FVector& Point, const FVector& Camera, const FRotator& Rotation, const FLensModel& Lens, FVector2D& Out)
{
    const FVector Local = Rotation.UnrotateVector(Point - Camera);
    if (Local.X <= 1.0)
    {
        return false;
    }
    Out = FVector2D(Local.Y / (Local.X * Lens.TanH), Local.Z / (Local.X * Lens.TanV));
    return true;
}

// The share of nine sight lines across Subject (as the camera sees it) that reach it with nothing in between.
double ClearShare(UWorld& World, const FSubject& Subject, const FVector& Camera)
{
    const FVector Extent = Subject.Box.GetExtent();
    const FVector Facing = (Subject.Centre - Camera).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FMath::Abs(Facing.Z) > 0.99 ? FVector::ForwardVector : FVector::UpVector, Facing).GetSafeNormal();
    const FVector Rise = FVector::CrossProduct(Facing, Side);
    const auto Reach = [&Extent](const FVector& Axis) { return 0.6 * (FMath::Abs(Axis.X) * Extent.X + FMath::Abs(Axis.Y) * Extent.Y + FMath::Abs(Axis.Z) * Extent.Z); };
    int32 Clear = 0;
    for (int32 Row = -1; Row <= 1; ++Row)
    {
        for (int32 Column = -1; Column <= 1; ++Column)
        {
            const FVector Point = Subject.Centre + Side * (Column * Reach(Side)) + Rise * (Row * Reach(Rise));
            FHitResult Hit;
            Clear += World.LineTraceSingleByChannel(Hit, Camera, Point, ECC_Visibility, Subject.Params) ? 0 : 1;
        }
    }
    return Clear / 9.0;
}

// The share of the frame that something other than Subject fills close to the camera: fifteen rays across the frame,
// each blocked when it meets a wall or a prop (not the ground: a surface facing up) nearer than a third of the way to
// the subject. A view past the edge of a wall or with a crate in its face shows the subject but is not a picture of it.
double Obstructed(UWorld& World, const FSubject& Subject, const FCandidate& View, const FLensModel& Lens, double Distance)
{
    int32 Blocked = 0, Rays = 0;
    for (int32 Row = -1; Row <= 1; ++Row)
    {
        for (int32 Column = -2; Column <= 2; ++Column)
        {
            const FVector Direction = View.Rotation.RotateVector(FVector(1.0, 0.4 * Column * Lens.TanH, 0.6 * Row * Lens.TanV)).GetSafeNormal();
            FHitResult Hit;
            ++Rays;
            if (World.LineTraceSingleByChannel(Hit, View.Location, View.Location + Direction * (Distance / 3.0), ECC_Visibility, Subject.Params) &&
                Hit.ImpactNormal.Z < 0.7)
            {
                ++Blocked;
            }
        }
    }
    return double(Blocked) / Rays;
}

// q: how well a view shows a subject. Zero out of frame; else the share of it in clear sight, times its size against a
// readable one (a quarter of the frame tall, less again once it overfills the frame), times how near the centre it sits,
// times the share of the frame not filled by something close (Obstructed).
double Shows(UWorld& World, const FSubject& Subject, const FCandidate& View, const FLensModel& Lens, double& OutSize)
{
    FVector2D Screen;
    OutSize = 0.0;
    if (!ProjectTo(Subject.Centre, View.Location, View.Rotation, Lens, Screen) || FMath::Abs(Screen.X) > 0.9 || FMath::Abs(Screen.Y) > 0.9)
    {
        return 0.0;
    }
    const double Distance = FMath::Max(1.0, FVector::Dist(View.Location, Subject.Centre));
    OutSize = Subject.Radius / (Distance * Lens.TanV); // its half height over the frame's
    const double Readable = FMath::Clamp(OutSize / 0.25, 0.0, 1.0) * (OutSize > 1.0 ? 1.0 / OutSize : 1.0);
    if (Readable <= 0.0)
    {
        return 0.0;
    }
    const double Off = FMath::Max(FMath::Abs(Screen.X), FMath::Abs(Screen.Y));
    return Readable * ClearShare(World, Subject, View.Location) * (1.0 - 0.3 * Off * Off) * (1.0 - Obstructed(World, Subject, View, Lens, Distance));
}

double Rounded(double V, double Step)
{
    return FMath::RoundToDouble(V * Step) / Step;
}

// The subjects a payload names (subjects, each weighted by weights in order, default 1), and every actor with tag.
bool ReadSubjects(UWorld& World, const TSharedPtr<FJsonObject>& Payload, TArray<FSubject>& Out, TArray<FString>& OutMissing, FString& OutError)
{
    TArray<TPair<FString, double>> Named;
    const TArray<FString> Names = McpHandlerUtils::GetStringArrayField(Payload, TEXT("subjects"));
    const TArray<TSharedPtr<FJsonValue>>* Weights = nullptr;
    Payload->TryGetArrayField(TEXT("weights"), Weights);
    if (Weights && Weights->Num() != Names.Num())
    {
        OutError = FString::Printf(TEXT("weights has %d entries for %d subjects: one each, in order."), Weights->Num(), Names.Num());
        return false;
    }
    for (int32 I = 0; I < Names.Num(); ++I)
    {
        Named.Add({Names[I], Weights ? (*Weights)[I]->AsNumber() : 1.0});
    }
    const FString Tag = GetJsonStringField(Payload, TEXT("tag"));
    TArray<TPair<AActor*, double>> Actors;
    for (const TPair<FString, double>& Name : Named)
    {
        AActor* Actor = Name.Key.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name.Key, true);
        if (!Actor)
        {
            OutMissing.Add(Name.Key);
            continue;
        }
        if (Name.Value <= 0.0 || Name.Value > 100.0)
        {
            OutError = FString::Printf(TEXT("%s has weight %g: weights are above 0 and at most 100."), *Name.Key, Name.Value);
            return false;
        }
        if (!Actors.ContainsByPredicate([Actor](const TPair<AActor*, double>& P) { return P.Key == Actor; }))
        {
            Actors.Add({Actor, Name.Value});
        }
    }
    if (!Tag.IsEmpty())
    {
        for (TActorIterator<AActor> It(&World); It; ++It)
        {
            // A tag names no level: a path-restricted caller gets only the tagged actors in a level inside its prefixes.
            if (It->ActorHasTag(FName(*Tag)) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) &&
                !Actors.ContainsByPredicate([&](const TPair<AActor*, double>& P) { return P.Key == *It; }))
            {
                Actors.Add({*It, 1.0});
            }
        }
    }
    if (OutMissing.Num() > 0)
    {
        return false;
    }
    if (Actors.Num() == 0 || Actors.Num() > MaxSubjects)
    {
        OutError = FString::Printf(TEXT("Name 1 to %d subjects (subjects, or tag): %d found."), MaxSubjects, Actors.Num());
        return false;
    }
    for (const TPair<AActor*, double>& Pair : Actors)
    {
        FSubject Subject;
        Subject.Actor = Pair.Key;
        Subject.Label = Pair.Key->GetActorLabel();
        Subject.Weight = Pair.Value;
        // What it draws, not what collides: a prop with no collision is still shown, and one that draws nothing is not.
        const FBox Drawn = McpPlacement::DrawnBoundsIn(*Pair.Key, FTransform::Identity);
        if (!Drawn.IsValid || Drawn.GetExtent().IsNearlyZero())
        {
            OutError = FString::Printf(TEXT("%s draws nothing to show."), *Subject.Label);
            return false;
        }
        Subject.Box = Drawn;
        Subject.Centre = Drawn.GetCenter();
        Subject.Radius = Drawn.GetExtent().Size();
        Subject.Params = FCollisionQueryParams(SCENE_QUERY_STAT(McpStoreShotSight), true);
        TArray<AActor*> Attached;
        Pair.Key->GetAttachedActors(Attached);
        Attached.Add(Pair.Key);
        Subject.Params.AddIgnoredActors(Attached);
        Out.Add(MoveTemp(Subject));
    }
    return true;
}

// Rings of views round each subject and round the group, kept where a sphere of Clearance is clear of everything.
TArray<FCandidate> Candidates(UWorld& World, const TArray<FSubject>& Subjects, const FLensModel& Lens, double Clearance, int32& OutRejected)
{
    TArray<TPair<FVector, double>> Targets;
    FBox All(ForceInit);
    for (const FSubject& Subject : Subjects)
    {
        Targets.Add({Subject.Centre, Subject.Radius});
        All += Subject.Box;
    }
    if (Subjects.Num() > 1)
    {
        Targets.Add({All.GetCenter(), All.GetExtent().Size()});
    }
    const double HalfV = FMath::Atan(Lens.TanV);
    const FCollisionQueryParams Open(SCENE_QUERY_STAT(McpStoreShotClear), false);
    TArray<FCandidate> Out;
    OutRejected = 0;
    for (int32 T = 0; T < Targets.Num(); ++T)
    {
        const double Fit = Targets[T].Value / FMath::Sin(HalfV);
        for (const double Factor : Distances)
        {
            for (const double Elevation : Elevations)
            {
                for (int32 H = 0; H < Headings; ++H)
                {
                    const double Yaw = 2.0 * PI * H / Headings, Rise = FMath::DegreesToRadians(Elevation);
                    const FVector Away(FMath::Cos(Rise) * FMath::Cos(Yaw), FMath::Cos(Rise) * FMath::Sin(Yaw), FMath::Sin(Rise));
                    FCandidate View;
                    View.Location = Targets[T].Key + Away * (Fit * Factor);
                    View.Rotation = (-Away).Rotation();
                    View.Target = T;
                    bool bClear = !World.OverlapAnyTestByChannel(View.Location, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Clearance), Open);
                    for (const FSubject& Subject : Subjects)
                    {
                        bClear &= Subject.Box.ComputeSquaredDistanceToPoint(View.Location) >= Clearance * Clearance;
                    }
                    if (bClear)
                    {
                        Out.Add(View);
                    }
                    else
                    {
                        ++OutRejected;
                    }
                }
            }
        }
    }
    return Out;
}

McpLook::FView ViewOf(const FCandidate& Candidate, double Fov, const FIntPoint& Size)
{
    McpLook::FView View;
    View.Location = Candidate.Location;
    View.Rotation = Candidate.Rotation;
    View.Fov = static_cast<float>(Fov);
    View.Size = Size;
    View.Source = McpLook::ESource::Ldr;
    return View;
}

TArray<FString> ImagesIn(const FString& Folder)
{
    TArray<FString> Names;
    IFileManager::Get().FindFiles(Names, *(Folder / TEXT("*")), true, false);
    TArray<FString> Out;
    for (const FString& Name : Names)
    {
        const FString Extension = FPaths::GetExtension(Name).ToLower();
        if (Extension == TEXT("png") || Extension == TEXT("jpg") || Extension == TEXT("jpeg") || Extension == TEXT("bmp") || Extension == TEXT("exr"))
        {
            Out.Add(Folder / Name);
        }
    }
    Out.Sort();
    return Out;
}

// A project folder a payload names (outputDir/folder), else Default under Saved; false with OutError when unsafe. The
// default is held to the same rule as a named folder: no link on the way out of the project.
bool ResolveFolder(const FString& Asked, const FString& Default, FString& OutFolder, FString& OutError)
{
    if (Asked.IsEmpty())
    {
        OutFolder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Default);
        return McpValidateProjectSnapshotFilePath(OutFolder, OutError);
    }
    FString Safe;
    return McpResolveProjectFilePath(Asked, OutFolder, Safe, OutError);
}
} // namespace McpStoreShots::Views
