// Copyright (c) 2025 EngineWire Contributors

#include "FlowField/McpFlowField.h"

namespace McpFlowField
{
void Fringe(const FGrid& Grid, FFlow& Field)
{
	constexpr double NoWay = TNumericLimits<double>::Max();
	TArray<TPair<int32, int32>> Ring;  // (blocked cell, its best open neighbour)
	for (int32 Cell = 0; Cell < Grid.Num(); ++Cell)
	{
		if (Grid.Open(Cell))
		{
			continue;
		}
		int32 Best = INDEX_NONE;
		double BestTime = NoWay;
		// The way back keeps to the steps the solve takes: no ledge crossed, no blocked corner cut.
		ForEachNeighbour(Grid, Cell, [&](int32 Neighbour, int32 Dx, int32 Dy)
		{
			const double Time = CanStep(Grid, Cell, Dx, Dy) && Field.Arrival[Neighbour] < NoWay ? Field.Arrival[Neighbour] + Grid.CellCm * FMath::Sqrt(double(Dx * Dx + Dy * Dy)) : NoWay;
			if (Time < BestTime)
			{
				Best = Neighbour;
				BestTime = Time;
			}
		});
		if (Best != INDEX_NONE)
		{
			Ring.Emplace(Cell, Best);
		}
	}
	// Written after the scan, so a fringe cell never leads to another.
	for (const TPair<int32, int32>& Entry : Ring)
	{
		const int32 Cell = Entry.Key, Best = Entry.Value;
		const FVector2f Toward = FVector2f(Best % Grid.Width - Cell % Grid.Width, Best / Grid.Width - Cell / Grid.Width).GetSafeNormal();
		const FVector2f Bent = (Toward + Field.Direction[Best]).GetSafeNormal();
		Field.Direction[Cell] = Bent.IsNearlyZero() ? Toward : Bent;
		Field.Arrival[Cell] = Field.Arrival[Best] + Grid.CellCm * FVector2f(Best % Grid.Width - Cell % Grid.Width, Best / Grid.Width - Cell / Grid.Width).Size();
	}
}
} // namespace McpFlowField
