// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "FlowField/McpFlowField.h"

class AActor;
class ARecastNavMesh;
class FJsonObject;
class FJsonValue;
class UWorld;

// The level's navigation mesh read as a flow field grid. A cell is open where the navmesh covers its centre (the mesh is
// already shrunk by the agent's radius, so with cells no wider than that radius every wall the mesh leaves a gap for
// closes at least one cell), and costs what its nav area costs under the query filter (NavArea_Null and areas the
// filter excludes are blocked). A planar field takes one floor: each cell holds the navmesh point nearest FloorZ. Steps
// between neighbours whose floors differ by more than the agent can step and climb are cut, and Walkable() then proves
// each step the field takes with a navmesh raycast, cutting any the mesh does not join (a gap, a ledge) for the solve
// to route round.
namespace McpFlowFieldNav
{
struct FNavGrid
{
	McpFlowField::FGrid Grid;
	FVector Origin = FVector::ZeroVector;  // the centre of cell (0, 0) at FloorZ
	TArray<double> Z;                      // the navmesh height of each open cell
	ARecastNavMesh* NavMesh = nullptr;
	FSharedConstNavQueryFilter Query;      // the filter the cells were read with
	double RadiusCm = 0.0;
	double StepCm = 0.0;
	double SlopeDeg = 0.0;

	FVector At(int32 Cell) const
	{
		return FVector(Origin.X + (Cell % Grid.Width) * Grid.CellCm, Origin.Y + (Cell / Grid.Width) * Grid.CellCm, Z[Cell]);
	}
	/** The cell holding a point, INDEX_NONE outside the grid. */
	int32 CellOf(const FVector& Point) const
	{
		const int32 X = FMath::RoundToInt((Point.X - Origin.X) / Grid.CellCm), Y = FMath::RoundToInt((Point.Y - Origin.Y) / Grid.CellCm);
		return X >= 0 && Y >= 0 && X < Grid.Width && Y < Grid.Height ? Y * Grid.Width + X : INDEX_NONE;
	}
};

struct FReadError
{
	FString Code;
	FString Message;
};

/** The default navmesh's agent radius, or 0 when the level has none. */
double AgentRadius(UWorld* World);

/** The navigable area to sample: the named actor's bounds (a Nav Mesh Bounds Volume, a trigger box), else every Nav Mesh
 *  Bounds Volume's together. False with Error when there is none. */
bool Area(UWorld* World, const FString& ActorName, FBox& Out, FReadError& Error);

/** Samples Area every CellCm (Origin and size given: an existing field's own layout). False with Error (NO_NAVMESH,
 *  TOO_MANY_CELLS) when it cannot. FilterClass is a UNavigationQueryFilter class path or empty. */
bool Read(UWorld* World, const FBox& Bounds, double CellCm, int32 MaxCells, const FString& FilterClass, FNavGrid& Out,
	FReadError& Error, const FIntPoint* Size = nullptr, const FVector* Origin = nullptr);

/** Goals as cells: each entry an actor label or name, or [x, y, z]. False with Error (ACTOR_NOT_FOUND, GOAL_OFF_NAVMESH)
 *  naming the first that is not on an open cell. */
bool Goals(UWorld* World, const FNavGrid& Nav, const TArray<TSharedPtr<FJsonValue>>& Entries, TArray<int32>& Out,
	TArray<FString>& Names, FReadError& Error);

/** Raycasts every step Field takes along the navmesh; each step the mesh does not join goes into Bad (cell indices), and
 *  is cut in CutIn when given. Returns how many failed. */
int32 Walkable(const FNavGrid& Nav, const McpFlowField::FFlow& Field, TArray<int32>& Bad, McpFlowField::FGrid* CutIn = nullptr);

/** Solves from Goals, cutting the steps Walkable() refuses and solving again (up to 8 rounds), so the field only takes
 *  steps the navmesh joins. Bad keeps what still fails after the last round. */
McpFlowField::FFlow SolveWalkable(FNavGrid& Nav, const TArray<int32>& Goals, TArray<int32>& Bad, int32& Rounds);

/** {x, y, z} rounded to the cm. */
TSharedPtr<FJsonObject> Spot(const FVector& At);
} // namespace McpFlowFieldNav
