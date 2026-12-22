// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

// Charts packed by their shapes, not their rectangles: the Tetris-like horizon packing of Levy, Petitjean, Ray and
// Maillot (LSCM, SIGGRAPH 2002). Each tile keeps its horizon, the top of what is packed per column of cells; a chart,
// biggest first, is tried at every column and at four quarter turns of its smallest rectangle, dropped onto the
// horizon, and put where it leaves the least area between its lower edge and the horizon.

namespace McpBake
{
namespace
{
constexpr double Huge = TNumericLimits<double>::Max();

/** A chart at one turn and scale, in cells: per column its lowest and highest point (grown by the margin), and the
 *  turned, scaled chart's lower corner in UV. */
struct FFootprint
{
	double Angle = 0.0;
	FVector2d Min = FVector2d::ZeroVector;
	TArray<double> Bottom, Top;
	double Height = 0.0;
	int32 Grow = 0;
};

/** The lowest and highest y of triangle T inside the column x0 <= x <= x1 (vertices there and edge crossings). */
bool SlabRange(const FVector2d* T, double X0, double X1, double& Lo, double& Hi)
{
	Lo = Huge, Hi = -Huge;
	for (int32 I = 0; I < 3; ++I)
	{
		const FVector2d& P = T[I];
		const FVector2d& Q = T[(I + 1) % 3];
		if (P.X >= X0 && P.X <= X1) Lo = FMath::Min(Lo, P.Y), Hi = FMath::Max(Hi, P.Y);
		for (const double X : {X0, X1})
			if (P.X != Q.X && (P.X - X) * (Q.X - X) <= 0.0)
			{
				const double Y = P.Y + (X - P.X) / (Q.X - P.X) * (Q.Y - P.Y);
				Lo = FMath::Min(Lo, Y), Hi = FMath::Max(Hi, Y);
			}
	}
	return Lo <= Hi;
}

FFootprint Footprint(const FChart& Chart, double Angle, double K, int32 Cells, double Margin)
{
	FFootprint F;
	F.Angle = Angle;
	TArray<FVector2d> Q;
	Q.Reserve(Chart.Points.Num());
	FVector2d Lo(Huge), Hi(-Huge);
	for (const FVector2d& P : Chart.Points)
	{
		const FVector2d R = Turn(P, Angle) * K;
		Q.Add(R);
		Lo = FVector2d(FMath::Min(Lo.X, R.X), FMath::Min(Lo.Y, R.Y));
		Hi = FVector2d(FMath::Max(Hi.X, R.X), FMath::Max(Hi.Y, R.Y));
	}
	F.Min = Lo;
	// A turn wider than the tile, its margin included, fits nowhere: refused before a column of it is allocated (a
	// narrow chart laid along its length can span many times the tile's cells). The other turns are still tried.
	const double MarginCells = Margin * Cells;
	F.Grow = FMath::CeilToInt32(MarginCells);
	const double Span = (Hi.X - Lo.X) * Cells;
	if (!(Span + 2.0 * F.Grow <= double(Cells)))
	{
		F.Height = Huge;
		return F;
	}
	const int32 Width = FMath::Max(1, FMath::CeilToInt32(Span));
	TArray<double> Bottom, Top;
	Bottom.Init(Huge, Width);
	Top.Init(-Huge, Width);
	for (int32 T = 0; T + 2 < Q.Num(); T += 3)
	{
		const FVector2d C[3] = {(Q[T] - Lo) * Cells, (Q[T + 1] - Lo) * Cells, (Q[T + 2] - Lo) * Cells};
		const double X0 = FMath::Min3(C[0].X, C[1].X, C[2].X), X1 = FMath::Max3(C[0].X, C[1].X, C[2].X);
		const int32 First = FMath::Clamp(FMath::FloorToInt32(X0), 0, Width - 1);
		const int32 Last = FMath::Clamp(FMath::Max(First, FMath::CeilToInt32(X1) - 1), 0, Width - 1);
		for (int32 Col = First; Col <= Last; ++Col)
		{
			double A, B;
			if (!SlabRange(C, FMath::Max(double(Col), X0), FMath::Min(double(Col + 1), X1), A, B)) continue;
			Bottom[Col] = FMath::Min(Bottom[Col], A);
			Top[Col] = FMath::Max(Top[Col], B);
		}
	}
	// Grown by the margin: whole columns sideways, the margin itself up and down; the chart's corner sits at
	// (Grow, Margin) cells inside the footprint.
	F.Bottom.Init(Huge, Width + 2 * F.Grow);
	F.Top.Init(-Huge, Width + 2 * F.Grow);
	for (int32 Col = 0; Col < Width; ++Col)
	{
		if (Top[Col] < Bottom[Col]) continue;
		for (int32 J = Col; J <= Col + 2 * F.Grow; ++J)
		{
			F.Bottom[J] = FMath::Min(F.Bottom[J], Bottom[Col]);
			F.Top[J] = FMath::Max(F.Top[J], Top[Col] + 2.0 * MarginCells);
			F.Height = FMath::Max(F.Height, F.Top[J]);
		}
	}
	return F;
}

/** The best drop of F onto Sky (least area left under it), or false when it fits nowhere on the tile. */
bool Drop(const FFootprint& F, TArrayView<const double> Sky, int32 Cells, int32& OutX, double& OutY, double& OutWaste)
{
	const int32 Width = F.Bottom.Num();
	bool bFound = false;
	for (int32 X = 0; X + Width <= Cells; ++X)
	{
		double Y = 0.0;
		for (int32 C = 0; C < Width; ++C)
			if (F.Bottom[C] < Huge) Y = FMath::Max(Y, Sky[X + C] - F.Bottom[C]);
		if (Y + F.Height > Cells) continue;
		double Waste = 0.0;
		for (int32 C = 0; C < Width; ++C)
			if (F.Bottom[C] < Huge) Waste += Y + F.Bottom[C] - Sky[X + C];
		if (!bFound || Waste < OutWaste || (Waste == OutWaste && Y < OutY))
		{
			bFound = true;
			OutX = X, OutY = Y, OutWaste = Waste;
		}
	}
	return bFound;
}
} // namespace

bool Pack(TArray<FChart>& Charts, double Scale, int32 Tiles, double Margin, int32 Cells)
{
	TArray<int32> Order;
	for (int32 I = 0; I < Charts.Num(); ++I) Order.Add(I);
	auto Area = [&](const FChart& C) { return C.RectSize.X * C.RectSize.Y * C.SurfaceArea / FMath::Max(C.UvArea, 1e-30); };
	Order.Sort([&](int32 A, int32 B) { return Area(Charts[A]) > Area(Charts[B]); });
	TArray<TArray<double>> Sky;
	for (int32 T = 0; T < Tiles; ++T) Sky.AddDefaulted_GetRef().Init(0.0, Cells);
	for (const int32 I : Order)
	{
		FChart& Chart = Charts[I];
		const double K = Scale * FMath::Sqrt(Chart.SurfaceArea / FMath::Max(Chart.UvArea, 1e-30));
		bool bPlaced = false;
		for (int32 T = 0; T < Tiles && !bPlaced; ++T)
		{
			FFootprint Best;
			int32 BestX = 0;
			double BestY = 0.0, BestWaste = Huge;
			for (int32 Turn90 = 0; Turn90 < 4; ++Turn90)
			{
				FFootprint F = Footprint(Chart, Chart.Angle0 + Turn90 * UE_DOUBLE_HALF_PI, K, Cells, Margin);
				int32 X;
				double Y, Waste;
				if (F.Height > Cells || !Drop(F, Sky[T], Cells, X, Y, Waste) || Waste >= BestWaste) continue;
				Best = MoveTemp(F);
				BestX = X, BestY = Y, BestWaste = Waste;
			}
			if (BestWaste == Huge) continue;
			for (int32 C = 0; C < Best.Bottom.Num(); ++C)
				if (Best.Bottom[C] < Huge) Sky[T][BestX + C] = BestY + Best.Top[C];
			Chart.Tile = T;
			Chart.Angle = Best.Angle;
			Chart.RectMin = Best.Min / K;
			Chart.Offset = FVector2d(BestX + Best.Grow, BestY + Margin * Cells) / Cells;
			bPlaced = true;
		}
		if (!bPlaced) return false;
	}
	return true;
}

double FitScale(TArray<FChart>& Charts, int32 Tiles, double Margin, int32 Cells)
{
	double Area = 0.0;
	for (const FChart& C : Charts) Area += C.SurfaceArea;
	// No packing beats the tiles' whole area; bisect below it, keeping the largest scale that packed.
	double Lo = 0.0, Hi = FMath::Sqrt(Tiles / FMath::Max(Area, 1e-12));
	for (int32 I = 0; I < 16; ++I)
	{
		const double Mid = 0.5 * (Lo + Hi);
		(Pack(Charts, Mid, Tiles, Margin, Cells) ? Lo : Hi) = Mid;
	}
	return Lo > 0.0 && Pack(Charts, Lo, Tiles, Margin, Cells) ? Lo : 0.0;
}
} // namespace McpBake
