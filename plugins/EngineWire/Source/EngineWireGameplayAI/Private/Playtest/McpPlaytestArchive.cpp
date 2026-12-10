// Copyright (c) 2025 EngineWire Contributors
//
// The Go-Explore archive's parts: the cell a point falls in, the cell a round starts from (less often chosen and seen,
// likelier), and the actions that lead to a cell from the start.

#include "Playtest/McpPlaytest.h"

namespace McpPlaytest
{
FIntVector CellKey(const FVector& Feet, const FOptions& Options)
{
	return FIntVector(FMath::FloorToInt(Feet.X / Options.CellCm), FMath::FloorToInt(Feet.Y / Options.CellCm), FMath::FloorToInt(Feet.Z / Options.CellZCm));
}

int32 Pick(const TArray<FCell>& Cells, FRandomStream& Random)
{
	const auto Weight = [](const FCell& C) { return 1.0 / FMath::Sqrt(1.0 + C.Chosen) + 0.5 / FMath::Sqrt(1.0 + C.Seen); };
	double Sum = 0.0;
	for (const FCell& Cell : Cells)
	{
		Sum += Weight(Cell);
	}
	double Draw = Random.FRand() * Sum;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		Draw -= Weight(Cells[Index]);
		if (Draw <= 0.0)
		{
			return Index;
		}
	}
	return Cells.Num() - 1;
}

TArray<FAction> PathTo(const TArray<FCell>& Cells, int32 Cell)
{
	TArray<FAction> Path;
	for (int32 At = Cell; Cells.IsValidIndex(At); At = Cells[At].Parent)
	{
		Path.Insert(Cells[At].Actions, 0);
	}
	return Path;
}
} // namespace McpPlaytest
