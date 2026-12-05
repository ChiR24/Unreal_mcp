// Copyright (c) 2025 EngineWire Contributors

#include "Underwater/McpAirReach.h"

namespace McpAirReach
{
namespace
{
constexpr double Far = TNumericLimits<double>::Max();

struct FItem
{
	double Cm;
	int32 Cell;
	bool operator<(const FItem& Other) const { return Cm < Other.Cm; }
};

bool Open(const FGrid& Grid, int32 I, int32 J, int32 K)
{
	return I >= 0 && J >= 0 && K >= 0 && I < Grid.X && J < Grid.Y && K < Grid.Z && Grid.Cells[Grid.Index(I, J, K)] != ECell::Solid;
}
} // namespace

FReach Solve(const FGrid& Grid)
{
	FReach Reach;
	const int32 Num = Grid.Num();
	Reach.Distance.Init(Far, Num);
	TArray<int32> From;
	From.Init(INDEX_NONE, Num);
	TArray<FItem> Heap;
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		if (Grid.Cells[Cell] == ECell::Air)
		{
			Reach.Distance[Cell] = 0.0;
			Heap.HeapPush({0.0, Cell});
		}
		Reach.Water += Grid.Cells[Cell] == ECell::Water ? 1 : 0;
	}
	while (Heap.Num())
	{
		FItem Item;
		Heap.HeapPop(Item);
		if (Item.Cm > Reach.Distance[Item.Cell])
		{
			continue;
		}
		const FIntVector C = Grid.Coords(Item.Cell);
		for (int32 Dz = -1; Dz <= 1; ++Dz)
		{
			for (int32 Dy = -1; Dy <= 1; ++Dy)
			{
				for (int32 Dx = -1; Dx <= 1; ++Dx)
				{
					const int32 I = C.X + Dx, J = C.Y + Dy, K = C.Z + Dz;
					if ((!Dx && !Dy && !Dz) || !Open(Grid, I, J, K) || Grid.Cells[Grid.Index(I, J, K)] != ECell::Water)
					{
						continue;
					}
					// A diagonal step passes only between open cells, never through the edge or corner of rock.
					if ((Dx && !Open(Grid, C.X + Dx, C.Y, C.Z)) || (Dy && !Open(Grid, C.X, C.Y + Dy, C.Z)) || (Dz && !Open(Grid, C.X, C.Y, C.Z + Dz)))
					{
						continue;
					}
					// A step along all three axes also passes the three face diagonals it crosses: one of them rock and the
					// step cut through a rock edge.
					if (Dx && Dy && Dz && (!Open(Grid, C.X + Dx, C.Y + Dy, C.Z) || !Open(Grid, C.X + Dx, C.Y, C.Z + Dz) || !Open(Grid, C.X, C.Y + Dy, C.Z + Dz)))
					{
						continue;
					}
					const double Step = Grid.CellCm * FMath::Sqrt(static_cast<double>(Dx * Dx + Dy * Dy + Dz * Dz));
					const int32 To = Grid.Index(I, J, K);
					if (Item.Cm + Step < Reach.Distance[To])
					{
						Reach.Distance[To] = Item.Cm + Step;
						From[To] = Item.Cell;
						Heap.HeapPush({Item.Cm + Step, To});
					}
				}
			}
		}
	}
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		if (Grid.Cells[Cell] == ECell::Water && Reach.Distance[Cell] < Far)
		{
			++Reach.Reachable;
			if (Reach.Distance[Cell] > Reach.FarthestCm)
			{
				Reach.FarthestCm = Reach.Distance[Cell];
				Reach.Farthest = Cell;
			}
		}
	}
	for (int32 At = Reach.Farthest; At != INDEX_NONE; At = From[At])
	{
		Reach.PathToAir.Add(At);
	}
	return Reach;
}

TArray<int32> Traps(const FGrid& Grid, const FReach& Reach, double BreathCm, int32 Max)
{
	TArray<int32> Out;
	for (int32 Cell = 0; Cell < Grid.Num() && Out.Num() < Max; ++Cell)
	{
		if (Grid.Cells[Cell] == ECell::Water && Reach.Distance[Cell] < Far && 2.0 * Reach.Distance[Cell] > BreathCm)
		{
			Out.Add(Cell);
		}
	}
	return Out;
}
} // namespace McpAirReach
