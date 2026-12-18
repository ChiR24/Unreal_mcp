// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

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

/** Whether Stop is set, read at a check of Phase (tests see each check first). */
bool Halt(const TCHAR* Phase, const std::atomic<bool>* Stop)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (AtChartCheck) AtChartCheck(Phase);
#endif
	return Stop && Stop->load(std::memory_order_relaxed);
}

/** Sorts Points by X, then Y, in place (heapsort: no second buffer), checking Stop at its first step and every 65536
 *  steps after; false once it is set, the points part sorted. */
bool SortPoints(TArrayView<FVector2d> Points, const std::atomic<bool>* Stop)
{
	FVector2d* P = Points.GetData();
	const int64 N = Points.Num();
	uint32 Steps = 0;
	auto Due = [&Steps, Stop]() { return (Steps++ & 65535) == 0 && Halt(TEXT("sort"), Stop); };
	auto Less = [P](int64 A, int64 B) { return P[A].X < P[B].X || (P[A].X == P[B].X && P[A].Y < P[B].Y); };
	auto SiftDown = [P, &Less](int64 Root, int64 End)
	{
		for (int64 Child = 2 * Root + 1; Child < End; Root = Child, Child = 2 * Root + 1)
		{
			if (Child + 1 < End && Less(Child, Child + 1)) ++Child;
			if (!Less(Root, Child)) return;
			Swap(P[Root], P[Child]);
		}
	};
	for (int64 I = N / 2 - 1; I >= 0; --I)
	{
		if (Due()) return false;
		SiftDown(I, N);
	}
	for (int64 End = N - 1; End > 0; --End)
	{
		if (Due()) return false;
		Swap(P[0], P[End]);
		SiftDown(0, End);
	}
	return true;
}

void Bounds(TArrayView<const FVector2d> Points, double Angle, FVector2d& OutMin, FVector2d& OutSize)
{
	FVector2d Lo(TNumericLimits<double>::Max()), Hi(-TNumericLimits<double>::Max());
	for (const FVector2d& P : Points)
	{
		const FVector2d R = Turn(P, Angle);
		Lo = FVector2d(FMath::Min(Lo.X, R.X), FMath::Min(Lo.Y, R.Y));
		Hi = FVector2d(FMath::Max(Hi.X, R.X), FMath::Max(Hi.Y, R.Y));
	}
	OutMin = Lo;
	OutSize = Hi - Lo;
}
} // namespace

double MinAreaRect(TArrayView<const FVector2d> Points, FVector2d& OutMin, FVector2d& OutSize, const std::atomic<bool>* Stop)
{
	// The convex hull (Andrew's monotone chain), then every hull edge as a side of the rectangle: the smallest one has a
	// side on the hull (Freeman and Shapira). Rotating calipers (Toussaint 1983) try every side in one turn round the
	// hull: the points farthest along a side, away from it and back against it only move forward from side to side.
	TArray<FVector2d> Sorted(Points.GetData(), Points.Num());
	if (!SortPoints(Sorted, Stop)) return 0.0;
	TArray<FVector2d> Hull;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		const int32 Base = Hull.Num();
		for (int32 I = 0; I < Sorted.Num(); ++I)
		{
			if ((I & 65535) == 0 && Halt(TEXT("hull"), Stop)) return 0.0;
			const FVector2d& P = Sorted[Pass == 0 ? I : Sorted.Num() - 1 - I];
			while (Hull.Num() >= Base + 2 && Cross(Hull[Hull.Num() - 2], Hull.Last(), P) <= 0.0) Hull.Pop();
			Hull.Add(P);
		}
		Hull.Pop();
	}
	// The hull runs counter-clockwise, so the inside lies left of each side. Counters count on past the hull's end.
	const int64 H = Hull.Num();
	auto At = [&Hull, H](int64 K) -> const FVector2d& { return Hull[int32(K % H)]; };
	auto Advance = [&At](int64& K, int64 Limit, const FVector2d& Dir, double Sign)
	{
		while (K < Limit && Sign * ((At(K + 1) - At(K)) | Dir) > 0.0) ++K;
	};
	double Best = 0.0, BestArea = TNumericLimits<double>::Max(), BestRound = TNumericLimits<double>::Max();
	int64 Far = 0, Top = 0, Back = 0;
	for (int64 I = 0; I < H; ++I)
	{
		if ((I & 65535) == 0 && Halt(TEXT("sides"), Stop)) return 0.0;
		// The side's direction, its length first scaled to its longer part: GetSafeNormal alone gives a side shorter than
		// 1e-4 (a dense chart's hull) none, and a side with no direction would win with no area.
		const FVector2d E = At(I + 1) - At(I);
		const double Long = FMath::Max(FMath::Abs(E.X), FMath::Abs(E.Y));
		if (Long <= 0.0) continue;
		const FVector2d U = (E / Long).GetSafeNormal(), N(-U.Y, U.X);
		Far = FMath::Max(Far, I + 1);
		Advance(Far, I + H, U, 1.0);
		Top = FMath::Max(Top, Far);
		Advance(Top, I + H, N, 1.0);
		Back = FMath::Max(Back, Top);
		Advance(Back, I + H, U, -1.0);
		const double Width = (At(Far) - At(Back)) | U, Height = (At(Top) - At(I)) | N;
		// The smallest area; of areas equal but for rounding, the smaller perimeter (the squarer rectangle packs closer:
		// a right triangle stands on a leg in its square, not on its long side), then the first side.
		const bool bSmaller = Width * Height < BestArea * (1.0 - 1e-9);
		if (bSmaller || (Width * Height <= BestArea * (1.0 + 1e-9) && Width + Height < BestRound * (1.0 - 1e-9)))
		{
			BestArea = Width * Height;
			BestRound = Width + Height;
			Best = -FMath::Atan2(E.Y, E.X);
		}
	}
	Bounds(Hull.Num() ? TArrayView<const FVector2d>(Hull) : Points, Best, OutMin, OutSize);
	// Lying flat (wider than tall), the first of the four quarter turns packing tries.
	if (OutSize.Y > OutSize.X)
	{
		Best += UE_DOUBLE_HALF_PI;
		Bounds(Hull.Num() ? TArrayView<const FVector2d>(Hull) : Points, Best, OutMin, OutSize);
	}
	return Best;
}

TArray<FChart> FindCharts(TArrayView<const FVector3d> Pos, TArrayView<const FVector2d> Uv, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop](const TCHAR* Phase, int32 Index) { return (Index & 65535) == 0 && Halt(Phase, Stop); };
	// A corner's identity is its place and its UV: two triangles join across an edge whose ends share both.
	const int32 Tris = Pos.Num() / 3;
	TMap<FString, int32> CornerIds;
	TArray<int32> Ids;
	Ids.SetNumUninitialized(Pos.Num());
	for (int32 C = 0; C < Pos.Num(); ++C)
	{
		if (Stopped(TEXT("corners"), C)) return {};
		const FString Key = FString::Printf(TEXT("%lld,%lld,%lld,%lld,%lld"), FMath::RoundToInt64(Pos[C].X * 1e4), FMath::RoundToInt64(Pos[C].Y * 1e4), FMath::RoundToInt64(Pos[C].Z * 1e4),
			FMath::RoundToInt64(Uv[C].X * 1e6), FMath::RoundToInt64(Uv[C].Y * 1e6));
		Ids[C] = CornerIds.FindOrAdd(Key, CornerIds.Num());
	}
	TArray<int32> Parent;
	Parent.SetNumUninitialized(Tris);
	for (int32 T = 0; T < Tris; ++T) Parent[T] = T;
	TMap<uint64, int32> EdgeTri;
	for (int32 T = 0; T < Tris; ++T)
	{
		if (Stopped(TEXT("edges"), T)) return {};
		for (int32 E = 0; E < 3; ++E)
		{
			const uint32 A = Ids[T * 3 + E], B = Ids[T * 3 + (E + 1) % 3];
			const uint64 Key = (uint64(FMath::Min(A, B)) << 32) | FMath::Max(A, B);
			if (const int32* Other = EdgeTri.Find(Key)) Parent[Find(Parent, T)] = Find(Parent, *Other);
			else EdgeTri.Add(Key, T);
		}
	}
	TMap<int32, int32> RootChart;
	TArray<FChart> Charts;
	for (int32 T = 0; T < Tris; ++T)
	{
		if (Stopped(TEXT("charts"), T)) return {};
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
		for (int32 I = 0; I < Chart.Triangles.Num(); ++I)
		{
			if (Stopped(TEXT("points"), I)) return {};
			const int32 T = Chart.Triangles[I];
			Chart.Points.Append({Uv[T * 3], Uv[T * 3 + 1], Uv[T * 3 + 2]});
		}
		Chart.Angle = Chart.Angle0 = MinAreaRect(Chart.Points, Chart.RectMin, Chart.RectSize, Stop);
		if (Stop && Stop->load(std::memory_order_relaxed)) return {};
	}
	return Charts;
}

FVector2d PackedUv(const FChart& Chart, double Scale, const FVector2d& Uv)
{
	const double F = Scale * FMath::Sqrt(Chart.SurfaceArea / Chart.UvArea);
	return (Turn(Uv, Chart.Angle) - Chart.RectMin) * F + Chart.Offset + FVector2d(Chart.Tile, 0.0);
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
