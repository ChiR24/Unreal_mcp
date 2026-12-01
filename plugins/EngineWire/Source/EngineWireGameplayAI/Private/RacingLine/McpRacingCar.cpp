// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingLine.h"

// The car model the speed profile runs on, and the fits measure_racing_car makes from a vehicle's test runs: the
// acceleration and braking at each speed (the speed-dependent edge of the g-g-v diagram, Heilmeier et al. 2019), the
// sustained cornering grip, and the curvature each unit of steering gives at each speed.
namespace McpRacingLine
{
double Lookup(const TArray<FVector2D>& Table, double X, double Fallback)
{
	if (Table.Num() == 0)
	{
		return Fallback;
	}
	if (X <= Table[0].X)
	{
		return Table[0].Y;
	}
	for (int32 I = 1; I < Table.Num(); ++I)
	{
		if (X <= Table[I].X)
		{
			const double T = (X - Table[I - 1].X) / FMath::Max(1e-9, Table[I].X - Table[I - 1].X);
			return FMath::Lerp(Table[I - 1].Y, Table[I].Y, T);
		}
	}
	return Table.Last().Y;
}

double FCar::AccelAt(double Speed) const
{
	return FMath::Max(1.0, Lookup(AccelBySpeed, Speed, Accel));
}

double FCar::BrakeAt(double Speed) const
{
	return FMath::Max(1.0, Lookup(BrakeBySpeed, Speed, Brake));
}

double FCar::CoastAt(double Speed) const
{
	return FMath::Max(0.0, Lookup(CoastBySpeed, Speed, 0.0));
}

double FCar::PedalFor(double Asked, double Speed) const
{
	// Full throttle gives AccelAt net of the road load C, so the engine alone gives AccelAt + C; full brake likewise.
	const double C = CoastAt(Speed);
	if (Asked >= -C)
	{
		return FMath::Clamp((Asked + C) / (AccelAt(Speed) + C), 0.0, 1.0);
	}
	return -FMath::Clamp((-Asked - C) / FMath::Max(1.0, BrakeAt(Speed) - C), 0.0, 1.0);
}

FVector2D FitRoadLoad(const TArray<FVector2D>& Decel)
{
	// Normal equations of d = c0 + c2 x with x = v^2.
	double N = 0.0, Sx = 0.0, Sxx = 0.0, Sy = 0.0, Sxy = 0.0;
	for (const FVector2D& Row : Decel)
	{
		const double X = Row.X * Row.X;
		N += 1.0;
		Sx += X;
		Sxx += X * X;
		Sy += Row.Y;
		Sxy += X * Row.Y;
	}
	const double Det = N * Sxx - Sx * Sx;
	if (N < 2.0 || FMath::Abs(Det) < 1e-12)
	{
		return N > 0.0 ? FVector2D(Sy / N, 0.0) : FVector2D::ZeroVector;
	}
	const double C2 = (N * Sxy - Sx * Sy) / Det;
	return FVector2D((Sy - C2 * Sx) / N, C2);
}

TArray<FVector2D> RateBySpeed(const TArray<FVector2D>& Run, double BinCm, bool bFalling)
{
	TArray<FVector2D> Out;
	if (Run.Num() < 2 || BinCm <= 0.0)
	{
		return Out;
	}
	// The time the run first reaches each multiple of BinCm, interpolated between samples.
	TMap<int32, double> Reached;
	for (int32 I = 1; I < Run.Num(); ++I)
	{
		const double A = Run[I - 1].Y, B = Run[I].Y;
		if (bFalling ? B >= A : B <= A)
		{
			continue;
		}
		const int32 First = bFalling ? FMath::FloorToInt(A / BinCm) : FMath::FloorToInt(A / BinCm) + 1;
		const int32 Last = bFalling ? FMath::CeilToInt(B / BinCm) : FMath::FloorToInt(B / BinCm);
		for (int32 K = First; bFalling ? K >= Last : K <= Last; K += bFalling ? -1 : 1)
		{
			if (!Reached.Contains(K))
			{
				Reached.Add(K, FMath::Lerp(Run[I - 1].X, Run[I].X, (K * BinCm - A) / (B - A)));
			}
		}
	}
	for (const TPair<int32, double>& Edge : Reached)
	{
		const int32 Other = Edge.Key + 1;
		if (const double* Then = Reached.Find(Other))
		{
			const double Took = FMath::Abs(*Then - Edge.Value);
			if (Took > 1e-6)
			{
				Out.Emplace((Edge.Key + 0.5) * BinCm, BinCm / Took);
			}
		}
	}
	Out.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
	return Out;
}

double SustainedPeak(const TArray<FVector2D>& Series, double WindowSeconds)
{
	double Best = 0.0, Sum = 0.0;
	int32 From = 0;
	for (int32 I = 0; I < Series.Num(); ++I)
	{
		Sum += Series[I].Y;
		while (Series[I].X - Series[From].X > WindowSeconds)
		{
			Sum -= Series[From++].Y;
		}
		if (Series[I].X - Series[From].X >= 0.5 * WindowSeconds)
		{
			Best = FMath::Max(Best, Sum / (I - From + 1));
		}
	}
	return Best;
}

TArray<FVector2D> MedianBySpeed(const TArray<FVector2D>& Samples, double BinCm, int32 MinSamples)
{
	TMap<int32, TArray<double>> Bins;
	for (const FVector2D& Each : Samples)
	{
		Bins.FindOrAdd(FMath::FloorToInt(Each.X / BinCm)).Add(Each.Y);
	}
	TArray<FVector2D> Out;
	for (TPair<int32, TArray<double>>& Bin : Bins)
	{
		if (Bin.Value.Num() >= MinSamples)
		{
			Bin.Value.Sort();
			Out.Emplace((Bin.Key + 0.5) * BinCm, Bin.Value[Bin.Value.Num() / 2]);
		}
	}
	Out.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
	return Out;
}
} // namespace McpRacingLine
