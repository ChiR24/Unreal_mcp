// Copyright (c) 2025 EngineWire Contributors
//
// place_smart_objects's spot search: candidates every 5 degrees on a ring just outside the actor's bounds, kept where
// the navmesh is under them, an agent's capsule fits and an agent can walk to them from a point (else the largest
// group of them the navmesh joins), then chosen spread out (farthest-point sampling).

#include "Crowd/McpCrowdPlaceSpots.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace McpCrowd
{
namespace
{
// A complete navmesh path from A to B.
bool PathJoins(UWorld* World, const FVector& A, const FVector& B)
{
	const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, A, B);
	return Path && Path->IsValid() && !Path->IsPartial();
}

// The clear spots an agent can walk to from From; with no From, the largest group of them the navmesh joins (a spot
// boxed in behind the actor is joined only to its neighbours there).
TArray<FRingSpot> WalkableSpots(UWorld* World, const TArray<FRingSpot>& Clear, const FVector* From, FRingTurnedDown& Down)
{
	TArray<int32> GroupOf, Firsts, Sizes;
	for (int32 S = 0; S < Clear.Num(); ++S)
	{
		int32 Group = From ? (PathJoins(World, *From, Clear[S].At) ? 0 : 1) : Firsts.IndexOfByPredicate([&](int32 F) { return PathJoins(World, Clear[F].At, Clear[S].At); });
		if (Group == INDEX_NONE)
		{
			Group = Firsts.Add(S);
		}
		GroupOf.Add(Group);
		Sizes.SetNumZeroed(FMath::Max(Sizes.Num(), Group + 1));
		++Sizes[Group];
	}
	int32 Main = 0;
	for (int32 G = 1; G < Sizes.Num() && !From; ++G)
	{
		Main = Sizes[G] > Sizes[Main] ? G : Main;
	}
	TArray<FRingSpot> Out;
	for (int32 S = 0; S < Clear.Num(); ++S)
	{
		if (GroupOf[S] == Main)
		{
			Out.Add(Clear[S]);
		}
		else
		{
			++Down.Cut;
		}
	}
	return Out;
}
} // namespace

// Clear standing spots round Owner that WalkableSpots keeps, Count of them as far apart as they go.
TArray<FRingSpot> RingSpots(UWorld* World, AActor* Owner, int32 Count, double Radius, double HalfHeight, const FVector* From, FRingTurnedDown& Down)
{
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	FVector Centre, Extent;
	Owner->GetActorBounds(true, Centre, Extent);
	const double Ring = FMath::Max(Extent.X, Extent.Y) + Radius + 10.0;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpCrowdPlace), false);
	Params.AddIgnoredActor(Owner);
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	const FCollisionShape Capsule = FCollisionShape::MakeCapsule(static_cast<float>(Radius * 0.9), static_cast<float>(FMath::Max(Radius, HalfHeight - 2.0)));
	TArray<FRingSpot> Clear;
	for (int32 Step = 0; Step < 72 && NavSys; ++Step)
	{
		const double Angle = FMath::DegreesToRadians(Step * 5.0);
		const FVector Want = Centre + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Ring - FVector(0.0, 0.0, Extent.Z);
		FNavLocation On;
		if (!NavSys->ProjectPointToNavigation(Want, On, FVector(Radius, Radius, Extent.Z + HalfHeight * 2.0)) || FVector::Dist2D(On.Location, Want) > Radius)
		{
			++Down.OffNavmesh;
			continue;
		}
		if (World->OverlapBlockingTestByChannel(On.Location + FVector(0.0, 0.0, HalfHeight + 10.0), FQuat::Identity, ECC_Pawn, Capsule, Params))
		{
			++Down.Blocked;
			continue;
		}
		Clear.Add({On.Location, (Centre - On.Location).Rotation().Yaw});
	}
	const TArray<FRingSpot> Candidates = WalkableSpots(World, Clear, From, Down);
	// Farthest-point sampling: start at the first, then each time the candidate farthest from those taken.
	TArray<FRingSpot> Out;
	TArray<double> Near;
	Near.Init(TNumericLimits<double>::Max(), Candidates.Num());
	for (int32 Pick = 0; Pick < Count && Pick < Candidates.Num(); ++Pick)
	{
		int32 Best = 0;
		if (Pick)
		{
			for (int32 C = 1; C < Candidates.Num(); ++C)
			{
				Best = Near[C] > Near[Best] ? C : Best;
			}
			if (Near[Best] < 2.0 * Radius * 0.9)
			{
				break;  // no room for one more agent
			}
		}
		Out.Add(Candidates[Best]);
		for (int32 C = 0; C < Candidates.Num(); ++C)
		{
			Near[C] = FMath::Min(Near[C], FVector::Dist2D(Candidates[C].At, Candidates[Best].At));
		}
	}
	return Out;
}
} // namespace McpCrowd
