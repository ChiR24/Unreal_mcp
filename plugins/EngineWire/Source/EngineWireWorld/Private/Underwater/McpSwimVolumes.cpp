// Copyright (c) 2025 EngineWire Contributors
//
// setup_swimming's volumes: each water body's water physics volumes, whose top is its surface (a lake or ocean one box;
// a river a chain of boxes along its course, each short enough that the surface falls no more than the tolerance).

#include "Underwater/McpUnderwater.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonValue.h"
#include "Domains/Volume/McpVolumeGeometry.h"
#include "EngineUtils.h"
#include "GameFramework/PhysicsVolume.h"
#include "Water/McpWaterScene.h"

namespace McpUnderwater
{
namespace
{
// Ground under a box of the water: the lowest of downward traces across it, so the volume reaches the deepest bed. The
// traces ask what blocks a pawn, as the swimmer meets it; the water's own collision only overlaps pawns, so it is passed.
double Bed(UWorld* World, const FVector& Centre, const FVector& Along, double HalfLength, double HalfWidth, double Surface, double Fallback)
{
	const FVector Across(-Along.Y, Along.X, 0.0);
	double Lowest = TNumericLimits<double>::Max();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpSwimBed), true);
	for (int32 I = -2; I <= 2; ++I)
	{
		for (int32 J = -2; J <= 2; ++J)
		{
			const FVector At = Centre + Along * (HalfLength * I / 2.0) + Across * (HalfWidth * J / 2.0);
			FHitResult Hit;
			if (World->LineTraceSingleByChannel(Hit, FVector(At.X, At.Y, Surface), FVector(At.X, At.Y, Surface - 100000.0), ECC_Pawn, Params))
			{
				Lowest = FMath::Min(Lowest, Hit.ImpactPoint.Z);
			}
		}
	}
	// Into the bed, so a swimmer at the bottom stays in water; with no ground under it, as deep as the body says.
	return FMath::Min(Lowest < TNumericLimits<double>::Max() ? Lowest : Fallback, Surface - 100.0) - 50.0;
}

APhysicsVolume* Box(UWorld* World, const FString& Label, const FString& Tag, const FVector& Centre, double Yaw, const FVector& Extent)
{
	APhysicsVolume* Volume = VolumeHelpers::SpawnVolumeActor<APhysicsVolume>(World, Label, Centre, FRotator(0.0, Yaw, 0.0), Extent);
	if (Volume)
	{
		Volume->bWaterVolume = true;
		Volume->FluidFriction = 0.3f;
		Volume->Priority = 1;  // above a level-wide physics volume, so the water wins inside it
		Volume->Tags.AddUnique(FName(*Tag));
	}
	return Volume;
}

} // namespace

// The volumes an earlier run made for the body.
TArray<AActor*> Earlier(UWorld* World, const McpWater::FBody& Body)
{
	const FName Tag(*(TEXT("McpSwim:") + Body.Actor->GetActorLabel()));
	TArray<AActor*> Old;
	for (TActorIterator<APhysicsVolume> It(World); It; ++It)
	{
		if (It->Tags.Contains(Tag))
		{
			Old.Add(*It);
		}
	}
	return Old;
}

// The body's volumes, replacing those an earlier run made for it.
int32 Fill(UWorld* World, const McpWater::FBody& Body, double ToleranceCm, TArray<TSharedPtr<FJsonValue>>& Made)
{
	const FString Name = Body.Actor->GetActorLabel();
	const FString Tag = TEXT("McpSwim:") + Name;
	for (AActor* Each : Earlier(World, Body))
	{
		World->EditorDestroyActor(Each, true);
	}
	TArray<APhysicsVolume*> Volumes;
	if (Body.Kind == McpWater::EKind::River && Body.Spline)
	{
		const double Length = Body.Spline->GetSplineLength();
		double From = 0.0;
		for (int32 Piece = 0; From < Length - 1.0 && Piece < 256; ++Piece)
		{
			// Grow the piece while its surface drops less than twice the tolerance (its mid height is then within it).
			const double StartZ = Body.Spline->GetLocationAtDistanceAlongSpline(From, ESplineCoordinateSpace::World).Z;
			double To = FMath::Min(Length, From + 200.0);
			while (To < Length && To - From < 5000.0 &&
				FMath::Abs(Body.Spline->GetLocationAtDistanceAlongSpline(FMath::Min(Length, To + 100.0), ESplineCoordinateSpace::World).Z - StartZ) <= 2.0 * ToleranceCm)
			{
				To = FMath::Min(Length, To + 100.0);
			}
			const FVector A = Body.Spline->GetLocationAtDistanceAlongSpline(From, ESplineCoordinateSpace::World);
			const FVector B = Body.Spline->GetLocationAtDistanceAlongSpline(To, ESplineCoordinateSpace::World);
			const float Key = Body.Spline->GetInputKeyAtDistanceAlongSpline(0.5 * (From + To));
			const double HalfWidth = 0.5 * McpWater::MetadataAt(Body, TEXT("RiverWidth"), Key, 1024.0);
			const FVector Along = (B - A).GetSafeNormal2D();
			const double Surface = 0.5 * (A.Z + B.Z);
			// Each box runs half a width past its ends, so the outside of a bend has no gap between two boxes.
			const double HalfLength = 0.5 * FVector::Dist2D(A, B) + HalfWidth;
			const FVector Mid = 0.5 * (A + B);
			const double Bottom = Bed(World, Mid, Along, HalfLength, HalfWidth, Surface, Surface - McpWater::MetadataAt(Body, TEXT("Depth"), Key, 400.0));
			const FVector Centre(Mid.X, Mid.Y, 0.5 * (Surface + Bottom));
			Volumes.Add(Box(World, FString::Printf(TEXT("%s_Swim_%d"), *Name, Piece), Tag, Centre, Along.Rotation().Yaw,
				FVector(HalfLength, HalfWidth, 0.5 * (Surface - Bottom))));
			From = To;
		}
	}
	else
	{
		const FBox Bounds = Body.Actor->GetComponentsBoundingBox(true);
		const FVector Mid = Bounds.GetCenter();
		const double Surface = McpWater::SurfaceZ(Body, Mid);
		const FVector Half = Bounds.GetExtent();
		const double Bottom = Bed(World, FVector(Mid.X, Mid.Y, Surface), FVector::ForwardVector, Half.X, Half.Y, Surface,
			FMath::Min(Bounds.Min.Z, Surface - McpWater::MetadataAt(Body, TEXT("Depth"), 0.f, 400.0)));
		Volumes.Add(Box(World, Name + TEXT("_Swim"), Tag, FVector(Mid.X, Mid.Y, 0.5 * (Surface + Bottom)), 0.0,
			FVector(Half.X, Half.Y, 0.5 * (Surface - Bottom))));
	}
	for (const APhysicsVolume* Volume : Volumes)
	{
		if (Volume)
		{
			Made.Add(MakeShared<FJsonValueString>(Volume->GetActorLabel()));
		}
	}
	return Volumes.Num();
}
} // namespace McpUnderwater
