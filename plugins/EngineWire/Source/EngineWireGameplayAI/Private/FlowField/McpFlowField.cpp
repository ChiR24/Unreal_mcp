// Copyright (c) 2025 EngineWire Contributors

#include "FlowField/McpFlowField.h"

namespace McpFlowField
{
namespace
{
constexpr double Far = TNumericLimits<double>::Max();

struct FHeapItem
{
	double Time;
	int32 Cell;
	bool operator<(const FHeapItem& Other) const { return Time < Other.Time; }
};

// The upwind update of the eikonal equation from the accepted values along each axis (Far where none).
double Upwind(double A, double B, double F)
{
	if (A > B)
	{
		Swap(A, B);
	}
	if (B >= Far || B - A >= F)
	{
		return A + F;
	}
	return 0.5 * (A + B + FMath::Sqrt(2.0 * F * F - (A - B) * (A - B)));
}

// A step from Cell to its neighbour (Dx, Dy) may not cut the corner of a blocked cell.
bool CanStep(const FGrid& Grid, int32 Cell, int32 Dx, int32 Dy)
{
	const int32 X = Cell % Grid.Width, Y = Cell / Grid.Width;
	const int32 To = (Y + Dy) * Grid.Width + X + Dx;
	if (!Grid.Open(To) || !Grid.Joined(Cell, Dx, Dy))
	{
		return false;
	}
	return !(Dx && Dy) || (Grid.Open(Y * Grid.Width + X + Dx) && Grid.Open((Y + Dy) * Grid.Width + X) &&
		Grid.Joined(Cell, Dx, 0) && Grid.Joined(Cell, 0, Dy));
}

double At(const FGrid& Grid, const FFlow& Field, int32 X, int32 Y)
{
	if (X < 0 || Y < 0 || X >= Grid.Width || Y >= Grid.Height)
	{
		return Far;
	}
	return Field.Arrival[Y * Grid.Width + X];
}

// The cell's downhill neighbour: the one the descent of T points at when that step is allowed and lower, else the
// lowest allowed neighbour (lower than the cell itself, which the marching order guarantees one is).
void Steer(const FGrid& Grid, FFlow& Field, int32 Cell)
{
	const int32 X = Cell % Grid.Width, Y = Cell / Grid.Width;
	const double Own = Field.Arrival[Cell];
	const auto Slope = [&](int32 Dx, int32 Dy)
	{
		const double Plus = At(Grid, Field, X + Dx, Y + Dy), Minus = At(Grid, Field, X - Dx, Y - Dy);
		if (Plus < Far && Minus < Far)
		{
			return 0.5 * (Plus - Minus);
		}
		return Plus < Far ? Plus - Own : Minus < Far ? Own - Minus : 0.0;
	};
	FVector2D Down(-Slope(1, 0), -Slope(0, 1));
	int32 Best = INDEX_NONE;
	double BestTime = Own;
	if (Down.SizeSquared() > 1e-12)
	{
		Down.Normalize();
		const int32 Dx = FMath::RoundToInt(Down.X * 1.0824), Dy = FMath::RoundToInt(Down.Y * 1.0824);  // to the 8 directions at 22.5 degrees
		if ((Dx || Dy) && X + Dx >= 0 && Y + Dy >= 0 && X + Dx < Grid.Width && Y + Dy < Grid.Height && CanStep(Grid, Cell, Dx, Dy) &&
			At(Grid, Field, X + Dx, Y + Dy) < Own)
		{
			Best = (Y + Dy) * Grid.Width + X + Dx;
		}
	}
	if (Best == INDEX_NONE)
	{
		ForEachNeighbour(Grid, Cell, [&](int32 Neighbour, int32 Dx, int32 Dy)
		{
			if (CanStep(Grid, Cell, Dx, Dy) && Field.Arrival[Neighbour] < BestTime)
			{
				Best = Neighbour;
				BestTime = Field.Arrival[Neighbour];
			}
		});
		Down = Best == INDEX_NONE ? FVector2D::ZeroVector
			: FVector2D(Best % Grid.Width - X, Best / Grid.Width - Y).GetSafeNormal();
	}
	Field.Next[Cell] = Best;
	Field.Direction[Cell] = Best == INDEX_NONE ? FVector2f::ZeroVector : FVector2f(Down);
}
} // namespace

FFlow Solve(const FGrid& Grid, const TArray<int32>& Goals)
{
	FFlow Field;
	const int32 Num = Grid.Num();
	Field.Arrival.Init(Far, Num);
	Field.Next.Init(INDEX_NONE, Num);
	Field.Direction.Init(FVector2f::ZeroVector, Num);
	TArray<bool> Accepted;
	Accepted.Init(false, Num);
	TArray<FHeapItem> Heap;
	for (const int32 Goal : Goals)
	{
		if (Goal >= 0 && Goal < Num && Grid.Open(Goal) && Field.Arrival[Goal] > 0.0)
		{
			Field.Arrival[Goal] = 0.0;
			Heap.HeapPush({0.0, Goal});
		}
	}
	static constexpr int32 AxisX[4] = {1, -1, 0, 0};
	static constexpr int32 AxisY[4] = {0, 0, 1, -1};
	while (Heap.Num())
	{
		FHeapItem Item;
		Heap.HeapPop(Item);
		if (Accepted[Item.Cell] || Item.Time > Field.Arrival[Item.Cell])
		{
			continue;
		}
		Accepted[Item.Cell] = true;
		const int32 X = Item.Cell % Grid.Width, Y = Item.Cell / Grid.Width;
		for (int32 K = 0; K < 4; ++K)
		{
			const int32 NX = X + AxisX[K], NY = Y + AxisY[K];
			const int32 N = NY * Grid.Width + NX;
			if (NX < 0 || NY < 0 || NX >= Grid.Width || NY >= Grid.Height || Accepted[N] || !Grid.Open(N))
			{
				continue;
			}
			// An accepted axis neighbour of N counts only where the step between them is joined.
			const auto Known = [&](int32 AX, int32 AY)
			{
				if (AX < 0 || AY < 0 || AX >= Grid.Width || AY >= Grid.Height || !Grid.Joined(N, AX - NX, AY - NY))
				{
					return Far;
				}
				const int32 A = AY * Grid.Width + AX;
				return Accepted[A] ? Field.Arrival[A] : Far;
			};
			const double Horizontal = FMath::Min(Known(NX - 1, NY), Known(NX + 1, NY));
			const double Vertical = FMath::Min(Known(NX, NY - 1), Known(NX, NY + 1));
			const double Time = Upwind(Horizontal, Vertical, Grid.Cost[N] * Grid.CellCm);
			if (Time < Field.Arrival[N])
			{
				Field.Arrival[N] = Time;
				Heap.HeapPush({Time, N});
			}
		}
	}
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		if (!Grid.Open(Cell))
		{
			continue;
		}
		++Field.Open;
		if (Field.Arrival[Cell] < Far)
		{
			++Field.Reached;
			if (Field.Arrival[Cell] > 0.0)
			{
				Steer(Grid, Field, Cell);
			}
		}
	}
	Fringe(Grid, Field);
	return Field;
}

FProof Prove(const FGrid& Grid, const FFlow& Field, const TArray<int32>& Goals)
{
	FProof Proof;
	const int32 Num = Grid.Num();
	// 1 reaches a goal, -1 does not, 0 not walked yet; a walk that meets a settled cell takes its answer.
	TArray<int8> Settled;
	Settled.Init(0, Num);
	TArray<int32> Steps;
	Steps.Init(0, Num);
	for (const int32 Goal : Goals)
	{
		if (Goal >= 0 && Goal < Num && Grid.Open(Goal))
		{
			Settled[Goal] = 1;
		}
	}
	TArray<int32> Walk;
	TSet<int32> OnWalk;
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		if (!Grid.Open(Cell))
		{
			continue;
		}
		++Proof.Open;
		if (Field.Arrival[Cell] >= Far)
		{
			if (Proof.Unreached.Num() < 64)
			{
				Proof.Unreached.Add(Cell);
			}
			++Proof.UnreachedCount;
			continue;
		}
		Walk.Reset();
		OnWalk.Reset();
		int32 At = Cell;
		while (Settled[At] == 0 && !OnWalk.Contains(At))
		{
			Walk.Add(At);
			OnWalk.Add(At);
			const int32 To = Field.Next[At];
			if (To == INDEX_NONE || !Grid.Open(To))
			{
				break;
			}
			At = To;
		}
		const bool bReaches = Settled[At] == 1;
		for (int32 Index = Walk.Num() - 1; Index >= 0; --Index)
		{
			Settled[Walk[Index]] = bReaches ? 1 : -1;
			Steps[Walk[Index]] = bReaches ? Steps[At] + (Walk.Num() - Index) : 0;
		}
		if (Settled[Cell] == 1)
		{
			++Proof.Reached;
			Proof.LongestWalk = FMath::Max(Proof.LongestWalk, Steps[Cell]);
			if (Field.Arrival[Cell] > Proof.MaxArrival)
			{
				Proof.MaxArrival = Field.Arrival[Cell];
				Proof.Farthest = Cell;
			}
		}
		else
		{
			if (Proof.Stuck.Num() < 64)
			{
				Proof.Stuck.Add(Cell);
			}
			++Proof.StuckCount;
		}
	}
	return Proof;
}
} // namespace McpFlowField
