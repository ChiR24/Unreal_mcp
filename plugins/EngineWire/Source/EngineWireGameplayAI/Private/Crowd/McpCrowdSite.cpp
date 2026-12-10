// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowd.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace McpCrowd
{
namespace
{
// How far HomesAround looks: this many rings of its grid round the centre, the last HomeRings - 1 spacings out.
constexpr int32 HomeRings = 64;

// The two ends to the centimetre, whole: a hash of them could collide and answer another pair's length.
TPair<FIntVector, FIntVector> PathKey(const FVector& A, const FVector& B)
{
	const auto Q = [](const FVector& V) { return FIntVector(FMath::RoundToInt(V.X), FMath::RoundToInt(V.Y), FMath::RoundToInt(V.Z)); };
	return TPair<FIntVector, FIntVector>(Q(A), Q(B));
}

UNavigationSystemV1* NavOf(UWorld* World)
{
	return World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
}
} // namespace

double FSite::PathCm(const FVector& A, const FVector& B)
{
	if (A.Equals(B, 1.0))
	{
		return 0.0;
	}
	const TPair<FIntVector, FIntVector> Id = PathKey(A, B);
	if (const double* Known = Paths.Find(Id))
	{
		return *Known;
	}
	const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, A, B);
	const double Length = Path && Path->IsValid() && !Path->IsPartial() ? Path->GetPathLength() : -1.0;
	Paths.Add(Id, Length); // one way only: a one-way nav link makes the walk back another length
	return Length;
}

FSite Survey(UWorld* World, const FSiteOptions& Options)
{
	FSite Site;
	Site.World = World;
	Site.Level = McpSmartObjects::Read(World, Options.Objects);
	Site.WalkCmS = FMath::Max(1.0, Options.WalkCmS);
	UNavigationSystemV1* NavSys = NavOf(World);
	const ARecastNavMesh* NavMesh = NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
	Site.RadiusCm = Options.RadiusCm > 0.0 ? Options.RadiusCm : NavMesh ? NavMesh->AgentRadius : 34.0;
	Site.HalfHeightCm = Options.HalfHeightCm > 0.0 ? Options.HalfHeightCm : NavMesh ? 0.5 * NavMesh->AgentHeight : 88.0;

	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpCrowdSurvey), false);
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	const FCollisionShape Capsule = FCollisionShape::MakeCapsule(static_cast<float>(Site.RadiusCm * 0.9), static_cast<float>(FMath::Max(Site.RadiusCm, Site.HalfHeightCm - 2.0)));
	for (const McpSmartObjects::FSlot& Slot : Site.Level.Slots)
	{
		const FVector At = Slot.World.GetLocation();
		Site.Stand.Add(At);
		FString& Why = Site.Unusable.AddDefaulted_GetRef();
		if (!Slot.bEnabled)
		{
			Why = TEXT("disabled");
			continue;
		}
		FNavLocation OnMesh;
		if (!NavSys || !NavSys->ProjectPointToNavigation(At, OnMesh, FVector(Site.RadiusCm * 3.0, Site.RadiusCm * 3.0, Site.HalfHeightCm * 2.0)))
		{
			Why = TEXT("off_navmesh");
			continue;
		}
		Site.Stand.Last() = OnMesh.Location;
		FCollisionQueryParams Own = Params;
		Own.AddIgnoredActor(Site.Level.Objects[Slot.Object].Owner);  // a seat stands in its bench
		// The agent stands at the slot itself (a seat may sit inside its bench, off the navmesh, so the object is ignored),
		// its feet at the navmesh's height there.
		if (World->OverlapBlockingTestByChannel(FVector(At.X, At.Y, OnMesh.Location.Z + Site.HalfHeightCm + 10.0), FQuat::Identity, ECC_Pawn, Capsule, Own))
		{
			Why = TEXT("blocked");
		}
	}
	return Site;
}

FDay Plan(FSite& Site, const FSchedule& Schedule, const TArray<FVector>& Homes, int32 StartPeriod)
{
	FDay Day;
	Day.Homes = Homes;
	Day.StartPeriod = StartPeriod;
	const int32 Agents = Homes.Num(), Periods = Schedule.Periods.Num();
	Day.Slot.SetNum(Periods);
	Day.Walk.SetNum(Periods);
	Day.Short.SetNum(Periods);
	Day.Activity.SetNum(Periods);
	TArray<FVector> Here = Homes;
	const auto Place = [&](int32 Slot, int32 Agent) { return Slot == INDEX_NONE ? Homes[Agent] : Site.Stand[Slot]; };

	for (int32 Step = 0; Step < Periods; ++Step)
	{
		const int32 P = (StartPeriod + Step) % Periods;
		const FPeriod& Period = Schedule.Periods[P];
		McpCrowdFlow::FProblem Problem;
		Problem.Agents = Agents;
		Problem.Demand = Period.Demand;
		TArray<int32> Used;  // the slots worth offering: usable, and serving an activity this period needs
		for (int32 S = 0; S < Site.Level.Slots.Num(); ++S)
		{
			if (!Site.Unusable[S].IsEmpty())
			{
				continue;
			}
			TArray<int32> Serves;
			for (int32 K = 0; K < Schedule.Activities.Num(); ++K)
			{
				if (Period.Demand[K] > 0 && Site.Level.Slots[S].Activities.HasTag(Schedule.Activities[K]))
				{
					Serves.Add(K);
				}
			}
			if (Serves.Num())
			{
				Used.Add(S);
				Problem.SlotServes.Add(MoveTemp(Serves));
			}
		}
		Problem.Slots = Used.Num();
		Problem.SlotCost.SetNum(Agents * Used.Num());
		Problem.HomeCost.SetNum(Agents);
		for (int32 A = 0; A < Agents; ++A)
		{
			for (int32 S = 0; S < Used.Num(); ++S)
			{
				const double Cm = Site.PathCm(Here[A], Site.Stand[Used[S]]);
				Problem.SlotCost[A * Used.Num() + S] = Cm < 0.0 ? -1.0 : Cm / Site.WalkCmS;
			}
			const double Home = Site.PathCm(Here[A], Homes[A]);
			Problem.HomeCost[A] = Home < 0.0 ? -1.0 : Home / Site.WalkCmS;
		}
		const McpCrowdFlow::FPlan Solved = McpCrowdFlow::Solve(Problem);
		Day.bComplete &= Solved.bComplete;
		Day.Short[P] = Solved.Short;
		Day.Slot[P].Init(INDEX_NONE, Agents);
		Day.Activity[P] = Solved.Activity;
		Day.Walk[P].Init(-1.0, Agents);
		for (int32 A = 0; A < Agents; ++A)
		{
			const int32 S = Solved.Slot[A] == INDEX_NONE ? INDEX_NONE : Used[Solved.Slot[A]];
			const double Cost = S == INDEX_NONE ? Problem.HomeCost[A] : Problem.SlotCost[A * Used.Num() + Solved.Slot[A]];
			Day.Slot[P][A] = S;
			Day.Walk[P][A] = Cost;
			if (Cost >= 0.0)
			{
				Here[A] = Place(S, A);
			}
		}
	}
	// Tomorrow the first period starts from tonight's places.
	Day.WrapWalk.Init(0.0, Agents);
	if (Periods > 1)
	{
		for (int32 A = 0; A < Agents; ++A)
		{
			const double Cm = Site.PathCm(Here[A], Place(Day.Slot[StartPeriod][A], A));
			Day.WrapWalk[A] = Cm < 0.0 ? -1.0 : Cm / Site.WalkCmS;
		}
	}
	return Day;
}

TArray<FVector> HomesAround(UWorld* World, const FVector& Centre, int32 Count, double Spacing)
{
	TArray<FVector> Out;
	UNavigationSystemV1* NavSys = NavOf(World);
	FNavLocation Origin;
	if (!NavSys || !NavSys->ProjectPointToNavigation(Centre, Origin, FVector(Spacing, Spacing, 500.0)))
	{
		return Out;
	}
	// Rings of a square grid outward from the centre; each point kept once it is on the navmesh, joined to the centre,
	// and Spacing from every point kept before.
	for (int32 Ring = 0; Out.Num() < Count && Ring < HomeRings; ++Ring)
	{
		for (int32 Dy = -Ring; Dy <= Ring && Out.Num() < Count; ++Dy)
		{
			for (int32 Dx = -Ring; Dx <= Ring && Out.Num() < Count; ++Dx)
			{
				if (FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy)) != Ring)
				{
					continue;
				}
				FNavLocation Point;
				const FVector Want = Origin.Location + FVector(Dx * Spacing, Dy * Spacing, 0.0);
				if (!NavSys->ProjectPointToNavigation(Want, Point, FVector(Spacing * 0.25, Spacing * 0.25, 200.0)))
				{
					continue;
				}
				if (Out.ContainsByPredicate([&](const FVector& Kept) { return FVector::Dist2D(Kept, Point.Location) < Spacing * 0.99; }))
				{
					continue;
				}
				const UNavigationPath* Path = Ring ? UNavigationSystemV1::FindPathToLocationSynchronously(World, Origin.Location, Point.Location) : nullptr;
				if (Ring && !(Path && Path->IsValid() && !Path->IsPartial()))
				{
					continue;
				}
				Out.Add(Point.Location);
			}
		}
	}
	return Out;
}

FString HomesShortWhy(const FVector& Centre, int32 Found, int32 Agents, double Spacing)
{
	const FString Home = FString::Printf(TEXT("home (%.0f, %.0f, %.0f)"), Centre.X, Centre.Y, Centre.Z);
	return Found == 0
		? FString::Printf(TEXT("No agent finds room round %s: no navmesh within %.0f cm of it across or 500 cm up or down (inside a solid, or off the nav mesh bounds?). Pick a point on open walkable floor."), *Home, Spacing)
		: FString::Printf(TEXT("Only %d of %d agents find room round %s: the search of the navmesh joined to it, points %.0f cm apart out to %.0f cm each way, found %d. Pick a point with more open floor round it, or fewer agents."), Found, Agents, *Home, Spacing, (HomeRings - 1) * Spacing, Found);
}
} // namespace McpCrowd
