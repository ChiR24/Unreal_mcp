// Copyright (c) 2025 EngineWire Contributors

#include "FlowField/McpFlowFieldNav.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Navigation/McpNavPrivate.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"

namespace McpFlowFieldNav
{
namespace
{
constexpr int32 MaxAreas = 64;  // RECAST_MAX_AREAS

ARecastNavMesh* DefaultNavMesh(UWorld* World)
{
	UNavigationSystemV1* NavSys = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	return NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
}
} // namespace

TSharedPtr<FJsonObject> Spot(const FVector& At)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("x"), FMath::RoundToDouble(At.X));
	Out->SetNumberField(TEXT("y"), FMath::RoundToDouble(At.Y));
	Out->SetNumberField(TEXT("z"), FMath::RoundToDouble(At.Z));
	return Out;
}

double AgentRadius(UWorld* World)
{
	const ARecastNavMesh* NavMesh = DefaultNavMesh(World);
	return NavMesh ? NavMesh->AgentRadius : 0.0;
}

bool Area(UWorld* World, const FString& ActorName, FBox& Out, FReadError& Error)
{
	Out = FBox(ForceInit);
	if (!ActorName.IsEmpty())
	{
		const AActor* Actor = FindActorByNameInWorldForMcp(World, ActorName, false);
		if (!Actor)
		{
			Error = {TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("area names '%s', which is no actor in the level."), *ActorName)};
			return false;
		}
		Out = Actor->GetComponentsBoundingBox(true);
	}
	else
	{
		for (TActorIterator<ANavMeshBoundsVolume> It(World); It; ++It)
		{
			Out += It->GetComponentsBoundingBox(true);
		}
	}
	if (!Out.IsValid)
	{
		Error = {TEXT("NO_NAVMESH"), TEXT("The level has no Nav Mesh Bounds Volume, so there is no navmesh to lay a flow field on (manage_ai create_nav_mesh_bounds adds one).")};
		return false;
	}
	return true;
}

bool Read(UWorld* World, const FBox& Bounds, double CellCm, int32 MaxCells, const FString& FilterClass, FNavGrid& Out,
	FReadError& Error, const FIntPoint* Size, const FVector* Origin)
{
	ARecastNavMesh* NavMesh = DefaultNavMesh(World);
	UNavigationSystemV1* NavSys = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	if (!NavMesh || !NavSys)
	{
		Error = {TEXT("NO_NAVMESH"), TEXT("The level has no built navmesh (a Nav Mesh Bounds Volume builds one; check that navigation is built).")};
		return false;
	}
	McpFlowField::FGrid& Grid = Out.Grid;
	Grid.CellCm = CellCm;
	Grid.Width = Size ? Size->X : FMath::Max(1, FMath::FloorToInt(Bounds.GetSize().X / CellCm) + 1);
	Grid.Height = Size ? Size->Y : FMath::Max(1, FMath::FloorToInt(Bounds.GetSize().Y / CellCm) + 1);
	if (static_cast<int64>(Grid.Width) * Grid.Height > MaxCells)
	{
		Error = {TEXT("TOO_MANY_CELLS"), FString::Printf(TEXT("The area is %d x %d cells of %.0f cm, more than maxCells (%d): raise cellCm or maxCells."), Grid.Width, Grid.Height, CellCm, MaxCells)};
		return false;
	}
	Out.Origin = Origin ? *Origin : FVector(Bounds.Min.X + 0.5 * (Bounds.GetSize().X - (Grid.Width - 1) * CellCm),
		Bounds.Min.Y + 0.5 * (Bounds.GetSize().Y - (Grid.Height - 1) * CellCm), Bounds.GetCenter().Z);
	Out.NavMesh = NavMesh;
	Out.RadiusCm = NavMesh->AgentRadius;
	Out.StepCm = McpNavigationHandlers::McpNavMeshResolution(NavMesh).AgentMaxStepHeight;  // the default resolution's, where each engine keeps it
	Out.SlopeDeg = NavMesh->AgentMaxSlope;

	UClass* Filter = FilterClass.IsEmpty() ? nullptr : LoadObject<UClass>(nullptr, *FilterClass);
	const FSharedConstNavQueryFilter Query = UNavigationQueryFilter::GetQueryFilter(*NavMesh, nullptr, Filter);
	float Costs[MaxAreas], Fixed[MaxAreas];
	for (int32 Id = 0; Id < MaxAreas; ++Id)
	{
		Costs[Id] = 1.f;
		Fixed[Id] = 0.f;
	}
	Out.Query = Query;
	if (Query.IsValid())
	{
		Query->GetAllAreaCosts(Costs, Fixed, MaxAreas);
	}
	const int32 Num = Grid.Num();
	Grid.Cost.Init(0.f, Num);
	Grid.Cut.Reset();
	Out.Z.Init(Out.Origin.Z, Num);
	// The centre must lie on the mesh: a horizontal reach of a fifth of a cell, and the whole area's height.
	const FVector Extent(0.2 * CellCm, 0.2 * CellCm, FMath::Max(0.5 * Bounds.GetSize().Z, 2.0 * CellCm));
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		const FVector Centre(Out.Origin.X + (Cell % Grid.Width) * CellCm, Out.Origin.Y + (Cell / Grid.Width) * CellCm, Out.Origin.Z);
		FNavLocation Hit;
		// The centre itself must be on the mesh, not merely near its edge.
		if (!NavSys->ProjectPointToNavigation(Centre, Hit, Extent, NavMesh, Query) || !Hit.HasNodeRef() || FVector::Dist2D(Hit.Location, Centre) > 1.0)
		{
			continue;
		}
		const uint32 AreaId = NavMesh->GetPolyAreaID(Hit.NodeRef);
		const float Cost = AreaId < static_cast<uint32>(MaxAreas) ? Costs[AreaId] : 1.f;
		if (Cost <= 0.f || Cost >= 1e30f)
		{
			continue;
		}
		Grid.Cost[Cell] = Cost;
		Out.Z[Cell] = Hit.Location.Z;
	}
	// A neighbour whose floor is higher than a step plus the slope over the distance is a ledge, not a walk.
	const double Climb = FMath::Tan(FMath::DegreesToRadians(FMath::Min(Out.SlopeDeg, 89.0)));
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		if (!Grid.Open(Cell))
		{
			continue;
		}
		McpFlowField::ForEachNeighbour(Grid, Cell, [&](int32 Neighbour, int32 Dx, int32 Dy)
		{
			if (Neighbour > Cell && Grid.Open(Neighbour) &&
				FMath::Abs(Out.Z[Neighbour] - Out.Z[Cell]) > Out.StepCm + CellCm * FMath::Sqrt(double(Dx * Dx + Dy * Dy)) * Climb)
			{
				Grid.CutStep(Cell, Dx, Dy);
			}
		});
	}
	return true;
}

bool Goals(UWorld* World, const FNavGrid& Nav, const TArray<TSharedPtr<FJsonValue>>& Entries, TArray<int32>& Out,
	TArray<FString>& Names, FReadError& Error)
{
	for (const TSharedPtr<FJsonValue>& Entry : Entries)
	{
		FVector Point;
		FString Name;
		const TArray<TSharedPtr<FJsonValue>>* Xyz = nullptr;
		if (Entry.IsValid() && Entry->TryGetArray(Xyz) && Xyz->Num() >= 2)
		{
			Point = FVector((*Xyz)[0]->AsNumber(), (*Xyz)[1]->AsNumber(), Xyz->Num() > 2 ? (*Xyz)[2]->AsNumber() : Nav.Origin.Z);
			Name = FString::Printf(TEXT("[%.0f, %.0f, %.0f]"), Point.X, Point.Y, Point.Z);
		}
		else
		{
			Name = Entry.IsValid() ? Entry->AsString() : FString();
			const AActor* Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, false);
			if (!Actor)
			{
				Error = {TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("goals names '%s', which is no actor in the level (give a label, a name or [x, y, z])."), *Name)};
				return false;
			}
			Point = Actor->GetActorLocation();
		}
		const int32 Cell = Nav.CellOf(Point);
		if (Cell == INDEX_NONE || !Nav.Grid.Open(Cell))
		{
			Error = {TEXT("GOAL_OFF_NAVMESH"), FString::Printf(TEXT("The goal %s is %s, so no unit can arrive there."), *Name,
				Cell == INDEX_NONE ? TEXT("outside the area sampled") : TEXT("on no navmesh (its cell's centre has no walkable floor)"))};
			return false;
		}
		Out.AddUnique(Cell);
		Names.Add(Name);
	}
	return true;
}

int32 Walkable(const FNavGrid& Nav, const McpFlowField::FFlow& Field, TArray<int32>& Bad, McpFlowField::FGrid* CutIn)
{
	// A step is a walk when the navmesh raycast along it hits no edge, and the last polygon the ray crossed holds the end at
	// its height (within a step). That is IsSegmentOnNavmesh's test made tolerant of an end that lies on the shared edge of
	// two polygons, where the polygon the end projects to is the neighbour of the one the ray stopped in; a ledge or a
	// floor above still fails. BatchRaycast never reports where the ray ended, so it cannot tell the floors apart.
	Bad.Reset();
	for (int32 Cell = 0; Cell < Nav.Grid.Num(); ++Cell)
	{
		const int32 To = Field.Next.IsValidIndex(Cell) ? Field.Next[Cell] : INDEX_NONE;
		if (To == INDEX_NONE)
		{
			continue;
		}
		const FVector From = Nav.At(Cell), End = Nav.At(To);
		FVector Hit;
		ARecastNavMesh::FRaycastResult Ray;
		bool bWalk = !ARecastNavMesh::NavMeshRaycast(Nav.NavMesh, From, End, Hit, Nav.Query, nullptr, Ray);
		if (bWalk)
		{
			FVector OnPoly;
			bWalk = Nav.NavMesh->GetClosestPointOnPoly(Ray.GetLastNodeRef(), End, OnPoly) &&
				FVector::Dist2D(OnPoly, End) <= 0.1 * Nav.Grid.CellCm && FMath::Abs(OnPoly.Z - End.Z) <= FMath::Max(Nav.StepCm, 1.0);
		}
		if (bWalk)
		{
			continue;
		}
		Bad.Add(Cell);
		if (CutIn)
		{
			CutIn->CutStep(Cell, To % Nav.Grid.Width - Cell % Nav.Grid.Width, To / Nav.Grid.Width - Cell / Nav.Grid.Width);
		}
	}
	return Bad.Num();
}

McpFlowField::FFlow SolveWalkable(FNavGrid& Nav, const TArray<int32>& Goals, TArray<int32>& Bad, int32& Rounds)
{
	McpFlowField::FFlow Field = McpFlowField::Solve(Nav.Grid, Goals);
	for (Rounds = 1; Rounds < 8 && Walkable(Nav, Field, Bad, &Nav.Grid) > 0; ++Rounds)
	{
		Field = McpFlowField::Solve(Nav.Grid, Goals);
	}
	Walkable(Nav, Field, Bad);
	return Field;
}
} // namespace McpFlowFieldNav
