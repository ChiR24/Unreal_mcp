// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingLine.h"

// The speed profile along a solved line and the self-crossing check: the parts of racing-line work that judge a line
// rather than shape it.
namespace McpRacingLine
{
namespace
{
// The fastest the car can go at Speed past a corner of Curvature with the grip left from turning, along Along.
double Reachable(double Speed, double Kappa, double Along, double Limit, double Grip, double Ds)
{
	const double Used = Speed * Speed * FMath::Abs(Kappa) / Grip;
	const double Left = Along * FMath::Sqrt(FMath::Max(0.0, 1.0 - Used * Used));
	return FMath::Min(Limit, FMath::Sqrt(Speed * Speed + 2.0 * Left * Ds));
}
} // namespace

void Profile(FLine& Line, const FCar& Car)
{
	const TArray<FVector2D>& P = Line.Points;
	const int32 N = P.Num();
	Line.Curvature.SetNum(N);
	Line.Speed.SetNum(N);
	TArray<double> Ds;
	Ds.SetNum(N);
	Line.LengthCm = 0.0;
	int32 Slowest = 0;
	for (int32 I = 0; I < N; ++I)
	{
		Line.Curvature[I] = Curvature(P[(I + N - 1) % N], P[I], P[(I + 1) % N]);
		Ds[I] = (P[(I + 1) % N] - P[I]).Size();
		Line.LengthCm += Ds[I];
		const double Kappa = FMath::Abs(Line.Curvature[I]);
		Line.Speed[I] = Kappa > 1e-12 ? FMath::Min(Car.TopSpeed, FMath::Sqrt(Car.LateralGrip / Kappa)) : Car.TopSpeed;
		Slowest = Line.Speed[I] < Line.Speed[Slowest] ? I : Slowest;
	}
	// Twice round from the slowest corner, which no pass can lower further, so the loop closes.
	for (int32 Step = 1; Step <= 2 * N; ++Step)
	{
		const int32 From = (Slowest + Step - 1) % N, To = (Slowest + Step) % N;
		Line.Speed[To] = FMath::Min(Line.Speed[To], Reachable(Line.Speed[From], Line.Curvature[From], Car.AccelAt(Line.Speed[From]), Car.TopSpeed, Car.LateralGrip, Ds[From]));
	}
	for (int32 Step = 1; Step <= 2 * N; ++Step)
	{
		const int32 From = (Slowest - Step + 1 + 2 * N) % N, To = (Slowest - Step + 2 * N) % N;
		Line.Speed[To] = FMath::Min(Line.Speed[To], Reachable(Line.Speed[From], Line.Curvature[From], Car.BrakeAt(Line.Speed[From]), Car.TopSpeed, Car.LateralGrip, Ds[To]));
	}
	Line.LapSeconds = 0.0;
	Line.Pedal.SetNum(N);
	for (int32 I = 0; I < N; ++I)
	{
		const double V = Line.Speed[I], Next = Line.Speed[(I + 1) % N];
		Line.LapSeconds += 2.0 * Ds[I] / FMath::Max(1.0, V + Next);
		// The acceleration the profile asks over the step, as a share of what the car has at that speed.
		const double Asked = (Next * Next - V * V) / (2.0 * FMath::Max(1.0, Ds[I]));
		Line.Pedal[I] = Car.PedalFor(Asked, V);
	}
}

bool Crosses(const TArray<FVector2D>& Loop, int32& OutA, int32& OutB)
{
	const int32 N = Loop.Num();
	for (int32 A = 0; A < N; ++A)
	{
		const FVector2D P = Loop[A], R = Loop[(A + 1) % N] - P;
		for (int32 B = A + 2; B < N; ++B)
		{
			if (A == 0 && B == N - 1)
			{
				continue;  // the closing segment touches the first
			}
			const FVector2D Q = Loop[B], S = Loop[(B + 1) % N] - Q;
			const double Den = Cross(R, S);
			if (FMath::Abs(Den) < 1e-12)
			{
				continue;
			}
			const double T = Cross(Q - P, S) / Den, U = Cross(Q - P, R) / Den;
			if (T > 0.0 && T < 1.0 && U > 0.0 && U < 1.0)
			{
				OutA = A;
				OutB = B;
				return true;
			}
		}
	}
	return false;
}
} // namespace McpRacingLine
