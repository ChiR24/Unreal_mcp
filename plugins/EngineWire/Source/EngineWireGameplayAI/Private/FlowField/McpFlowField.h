// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A flow field over a grid, the part of generate_flow_field and verify_flow_field that never touches the engine. Each
// cell holds the cost of crossing it (1 for open ground, higher for slow ground such as mud; 0 or below is blocked).
// The arrival time at every cell from the goals is the viscosity solution of the eikonal equation |grad T| = cost,
// computed with the Fast Marching Method (Sethian 1996): cells are accepted in order of arrival from a heap and each
// is updated from its accepted neighbours by the upwind quadratic. Unlike a Dijkstra over 8 neighbours, its paths are
// not bent to 45 degree steps. A cell's direction is the descent of T toward its lowest neighbour that is no farther from
// the goal along a free line, so a unit following the field never walks into a blocked cell and never stops short.
namespace McpFlowField
{
struct FGrid
{
	int32 Width = 0;
	int32 Height = 0;
	double CellCm = 100.0;
	TArray<float> Cost;  // per cell, row by row; <= 0 blocked
	TArray<uint8> Cut;   // optional, per cell: bit Bit(Dx, Dy) set where the step to that neighbour is no walk (a ledge)

	int32 Num() const { return Width * Height; }
	bool Open(int32 Index) const { return Cost[Index] > 0.f; }
	/** The bit of the neighbour (Dx, Dy) in Cut, for Dx, Dy in -1..1 and not both 0. */
	static uint8 Bit(int32 Dx, int32 Dy)
	{
		const int32 K = (Dy + 1) * 3 + (Dx + 1);
		return static_cast<uint8>(1u << (K > 4 ? K - 1 : K));
	}
	/** Whether the step from Index to its neighbour (Dx, Dy) is joined (no Cut bit on either side). */
	bool Joined(int32 Index, int32 Dx, int32 Dy) const
	{
		return Cut.Num() != Num() || (!(Cut[Index] & Bit(Dx, Dy)) && !(Cut[Index + Dy * Width + Dx] & Bit(-Dx, -Dy)));
	}
	/** Cuts the step between Index and its neighbour (Dx, Dy) both ways. */
	void CutStep(int32 Index, int32 Dx, int32 Dy)
	{
		if (Cut.Num() != Num())
		{
			Cut.Init(0, Num());
		}
		Cut[Index] |= Bit(Dx, Dy);
		Cut[Index + Dy * Width + Dx] |= Bit(-Dx, -Dy);
	}
};

struct FFlow
{
	TArray<double> Arrival;      // seconds per cm of cost: cm x cost from the nearest goal; TNumericLimits<double>::Max() unreached
	TArray<int32> Next;          // the neighbour each cell steps to, INDEX_NONE for a goal, a blocked or an unreached cell
	TArray<FVector2f> Direction; // unit direction of travel, zero where Next is INDEX_NONE
	int32 Open = 0;              // open cells
	int32 Reached = 0;           // open cells with a finite arrival
};

/** Whether a step from Cell to its neighbour (Dx, Dy) is walked: onto an open cell, over no ledge Cut, and on a diagonal
 *  without cutting the corner of a blocked or cut side. */
bool CanStep(const FGrid& Grid, int32 Cell, int32 Dx, int32 Dy);

/** Arrival and directions from Goals (cell indices; blocked ones are ignored), with the fringe filled (Fringe). */
FFlow Solve(const FGrid& Grid, const TArray<int32>& Goals);

/** Gives each blocked cell beside a reached open cell a way back: the direction to its best open neighbour, bent along
 *  that neighbour's own direction, and the arrival through it. A unit's centre is always on the navmesh, but near a wall
 *  it can sit nearer a blocked cell's centre than an open one's, and there a field with no direction would stop it. */
void Fringe(const FGrid& Grid, FFlow& Field);

struct FProof
{
	int32 Open = 0;
	int32 Reached = 0;                 // open cells whose walk ends at a goal
	TArray<int32> Unreached;           // open cells with no way to a goal (walled off), first 64
	int32 UnreachedCount = 0;
	TArray<int32> Stuck;               // open reached cells whose walk loops, stops or enters a blocked cell, first 64
	int32 StuckCount = 0;
	int32 LongestWalk = 0;             // steps
	double MaxArrival = 0.0;           // cm x cost of the farthest reached cell
	int32 Farthest = INDEX_NONE;
};

/** Walks the field from every open cell and proves each one reaches a goal, or names the cells that do not. */
FProof Prove(const FGrid& Grid, const FFlow& Field, const TArray<int32>& Goals);

/** The 8 neighbours of a cell inside the grid, as Visit(Neighbour, Dx, Dy). */
template <typename FVisit>
void ForEachNeighbour(const FGrid& Grid, int32 Index, FVisit&& Visit)
{
	const int32 X = Index % Grid.Width, Y = Index / Grid.Width;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 NX = X + Dx, NY = Y + Dy;
			if ((Dx || Dy) && NX >= 0 && NY >= 0 && NX < Grid.Width && NY < Grid.Height)
			{
				Visit(NY * Grid.Width + NX, Dx, Dy);
			}
		}
	}
}
} // namespace McpFlowField
