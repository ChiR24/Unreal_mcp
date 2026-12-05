// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// How far a swimmer is from air, the part of verify_underwater that never touches the engine. Space is a grid of
// cells, each solid, water or air (breathable: above the surface, or an air pocket above it inside a cave). The swim
// distance from every water cell to the nearest air is found by Dijkstra over the 26 neighbours with their true step
// lengths (a cell is entered only if it is water or air, and a diagonal step only past open cells). A swimmer who dives
// to a cell has used at least that distance of breath and needs it again to come back, so the water can be explored
// safely only where twice the distance fits the breath the character holds; a cell farther than that is a drowning trap.
namespace McpAirReach
{
enum class ECell : uint8
{
	Solid,
	Water,
	Air,
};

struct FGrid
{
	int32 X = 0, Y = 0, Z = 0;
	double CellCm = 100.0;
	TArray<ECell> Cells;  // x fastest, then y, then z (z up)

	int32 Num() const { return X * Y * Z; }
	int32 Index(int32 I, int32 J, int32 K) const { return (K * Y + J) * X + I; }
	FIntVector Coords(int32 Index) const { return FIntVector(Index % X, (Index / X) % Y, Index / (X * Y)); }
};

struct FReach
{
	TArray<double> Distance;   // cm of swimming to the nearest air, per cell; 0 for air, Max for solid or cut off
	int32 Water = 0;           // water cells
	int32 Reachable = 0;       // water cells joined to air through water
	int32 Farthest = INDEX_NONE;
	double FarthestCm = 0.0;
	TArray<int32> PathToAir;   // from the farthest cell to air
};

FReach Solve(const FGrid& Grid);

/** The water cells a swimmer cannot explore and come back from on BreathCm of swimming (2 x distance > BreathCm). */
TArray<int32> Traps(const FGrid& Grid, const FReach& Reach, double BreathCm, int32 Max = 64);
} // namespace McpAirReach
