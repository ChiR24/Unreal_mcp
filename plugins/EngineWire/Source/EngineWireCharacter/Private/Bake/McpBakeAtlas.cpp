// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"

namespace McpBake
{
namespace
{
int32 Find(TArray<int32>& Parent, int32 X)
{
	while (Parent[X] != X) X = Parent[X] = Parent[Parent[X]];
	return X;
}

double Cross(const FVector2d& O, const FVector2d& A, const FVector2d& B) { return (A.X - O.X) * (B.Y - O.Y) - (A.Y - O.Y) * (B.X - O.X); }

FVector2d Rotate(const FVector2d& P, double Angle)
{
	const double C = FMath::Cos(Angle), S = FMath::Sin(Angle);
	return FVector2d(C * P.X - S * P.Y, S * P.X + C * P.Y);
}

void Bounds(TArrayView<const FVector2d> Points, double Angle, FVector2d& OutMin, FVector2d& OutSize)
{
	FVector2d Lo(TNumericLimits<double>::Max()), Hi(-TNumericLimits<double>::Max());
	for (const FVector2d& P : Points)
	{
		const FVector2d R = Rotate(P, Angle);
		Lo = FVector2d(FMath::Min(Lo.X, R.X), FMath::Min(Lo.Y, R.Y));
		Hi = FVector2d(FMath::Max(Hi.X, R.X), FMath::Max(Hi.Y, R.Y));
	}
	OutMin = Lo;
	OutSize = Hi - Lo;
}
} // namespace

double MinAreaRect(TArrayView<const FVector2d> Points, FVector2d& OutMin, FVector2d& OutSize)
{
	// The convex hull (Andrew's monotone chain), then every hull edge as a side of the rectangle: the smallest one has a
	// side on the hull (Freeman and Shapira).
	TArray<FVector2d> Sorted(Points.GetData(), Points.Num());
	Sorted.Sort([](const FVector2d& A, const FVector2d& B) { return A.X < B.X || (A.X == B.X && A.Y < B.Y); });
	TArray<FVector2d> Hull;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		const int32 Base = Hull.Num();
		for (int32 I = 0; I < Sorted.Num(); ++I)
		{
			const FVector2d& P = Sorted[Pass == 0 ? I : Sorted.Num() - 1 - I];
			while (Hull.Num() >= Base + 2 && Cross(Hull[Hull.Num() - 2], Hull.Last(), P) <= 0.0) Hull.Pop();
			Hull.Add(P);
		}
		Hull.Pop();
	}
	double Best = 0.0, BestArea = TNumericLimits<double>::Max();
	for (int32 I = 0; I < Hull.Num(); ++I)
	{
		const FVector2d E = Hull[(I + 1) % Hull.Num()] - Hull[I];
		if (E.SizeSquared() <= 0.0) continue;
		const double Angle = -FMath::Atan2(E.Y, E.X);
		FVector2d Min, Size;
		Bounds(Hull, Angle, Min, Size);
		if (Size.X * Size.Y < BestArea)
		{
			BestArea = Size.X * Size.Y;
			Best = Angle;
		}
	}
	Bounds(Hull.Num() ? TArrayView<const FVector2d>(Hull) : Points, Best, OutMin, OutSize);
	// Lying flat (wider than tall) packs onto shelves with less waste.
	if (OutSize.Y > OutSize.X)
	{
		Best += UE_DOUBLE_HALF_PI;
		Bounds(Hull.Num() ? TArrayView<const FVector2d>(Hull) : Points, Best, OutMin, OutSize);
	}
	return Best;
}

TArray<FChart> FindCharts(TArrayView<const FVector3d> Pos, TArrayView<const FVector2d> Uv)
{
	// A corner's identity is its place and its UV: two triangles join across an edge whose ends share both.
	const int32 Tris = Pos.Num() / 3;
	TMap<FString, int32> CornerIds;
	TArray<int32> Ids;
	Ids.SetNumUninitialized(Pos.Num());
	for (int32 C = 0; C < Pos.Num(); ++C)
	{
		const FString Key = FString::Printf(TEXT("%lld,%lld,%lld,%lld,%lld"), FMath::RoundToInt64(Pos[C].X * 1e4), FMath::RoundToInt64(Pos[C].Y * 1e4), FMath::RoundToInt64(Pos[C].Z * 1e4),
			FMath::RoundToInt64(Uv[C].X * 1e6), FMath::RoundToInt64(Uv[C].Y * 1e6));
		Ids[C] = CornerIds.FindOrAdd(Key, CornerIds.Num());
	}
	TArray<int32> Parent;
	Parent.SetNumUninitialized(Tris);
	for (int32 T = 0; T < Tris; ++T) Parent[T] = T;
	TMap<uint64, int32> EdgeTri;
	for (int32 T = 0; T < Tris; ++T)
		for (int32 E = 0; E < 3; ++E)
		{
			const uint32 A = Ids[T * 3 + E], B = Ids[T * 3 + (E + 1) % 3];
			const uint64 Key = (uint64(FMath::Min(A, B)) << 32) | FMath::Max(A, B);
			if (const int32* Other = EdgeTri.Find(Key)) Parent[Find(Parent, T)] = Find(Parent, *Other);
			else EdgeTri.Add(Key, T);
		}
	TMap<int32, int32> RootChart;
	TArray<FChart> Charts;
	for (int32 T = 0; T < Tris; ++T)
	{
		const int32 Root = Find(Parent, T);
		int32* Index = RootChart.Find(Root);
		if (!Index) Index = &RootChart.Add(Root, Charts.AddDefaulted());
		FChart& Chart = Charts[*Index];
		Chart.Triangles.Add(T);
		Chart.SurfaceArea += 0.5 * ((Pos[T * 3 + 1] - Pos[T * 3]) ^ (Pos[T * 3 + 2] - Pos[T * 3])).Size();
		Chart.UvArea += 0.5 * FMath::Abs(Cross(Uv[T * 3], Uv[T * 3 + 1], Uv[T * 3 + 2]));
	}
	for (FChart& Chart : Charts)
	{
		TArray<FVector2d> Points;
		for (const int32 T : Chart.Triangles) Points.Append({Uv[T * 3], Uv[T * 3 + 1], Uv[T * 3 + 2]});
		Chart.Angle = MinAreaRect(Points, Chart.RectMin, Chart.RectSize);
	}
	return Charts;
}

bool Pack(TArray<FChart>& Charts, double Scale, int32 Tiles, double Margin)
{
	// Next-fit decreasing height: tallest first, left to right along shelves, shelves upward, then the next tile.
	TArray<int32> Order;
	for (int32 I = 0; I < Charts.Num(); ++I) Order.Add(I);
	auto Size = [&](const FChart& C) { return C.RectSize * (Scale * FMath::Sqrt(C.SurfaceArea / C.UvArea)) + FVector2d(2.0 * Margin); };
	Order.Sort([&](int32 A, int32 B) { return Size(Charts[A]).Y > Size(Charts[B]).Y; });
	int32 Tile = 0;
	double X = 0.0, ShelfY = 0.0, ShelfH = 0.0;
	for (const int32 I : Order)
	{
		const FVector2d S = Size(Charts[I]);
		if (S.X > 1.0 || S.Y > 1.0) return false;
		if (X + S.X > 1.0)
		{
			X = 0.0;
			ShelfY += ShelfH;
			ShelfH = 0.0;
		}
		if (ShelfY + S.Y > 1.0)
		{
			if (++Tile >= Tiles) return false;
			X = ShelfY = ShelfH = 0.0;
		}
		ShelfH = FMath::Max(ShelfH, S.Y);
		Charts[I].Tile = Tile;
		Charts[I].Offset = FVector2d(X + Margin, ShelfY + Margin);
		X += S.X;
	}
	return true;
}

double FitScale(TArray<FChart>& Charts, int32 Tiles, double Margin)
{
	double Area = 0.0;
	for (const FChart& C : Charts) Area += C.SurfaceArea;
	double Lo = 0.0, Hi = FMath::Sqrt(Tiles / FMath::Max(Area, 1e-12));
	for (int32 I = 0; I < 40; ++I)
	{
		const double Mid = 0.5 * (Lo + Hi);
		(Pack(Charts, Mid, Tiles, Margin) ? Lo : Hi) = Mid;
	}
	return Lo > 0.0 && Pack(Charts, Lo, Tiles, Margin) ? Lo : 0.0;
}

FVector2d PackedUv(const FChart& Chart, double Scale, const FVector2d& Uv)
{
	const double F = Scale * FMath::Sqrt(Chart.SurfaceArea / Chart.UvArea);
	return (Rotate(Uv, Chart.Angle) - Chart.RectMin) * F + Chart.Offset + FVector2d(Chart.Tile, 0.0);
}

double DensityCv(TArrayView<const FVector3d> Pos, TArrayView<const FVector2d> Uv, double Resolution, double* OutMean)
{
	double W = 0.0, Sum = 0.0, Sum2 = 0.0;
	for (int32 T = 0; T + 2 < Pos.Num(); T += 3)
	{
		const double A = 0.5 * ((Pos[T + 1] - Pos[T]) ^ (Pos[T + 2] - Pos[T])).Size();
		const double U = 0.5 * FMath::Abs(Cross(Uv[T], Uv[T + 1], Uv[T + 2]));
		if (A <= 1e-12) continue;
		const double D = Resolution * FMath::Sqrt(U / A);
		W += A;
		Sum += A * D;
		Sum2 += A * D * D;
	}
	if (W <= 0.0) return 0.0;
	const double Mean = Sum / W;
	if (OutMean) *OutMean = Mean;
	return Mean > 0.0 ? FMath::Sqrt(FMath::Max(0.0, Sum2 / W - Mean * Mean)) / Mean : 0.0;
}
} // namespace McpBake
