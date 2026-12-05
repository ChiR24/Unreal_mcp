// Copyright (c) 2025 EngineWire Contributors

#include "Water/McpBuoyancy.h"

namespace McpBuoyancy
{
namespace
{
// The summed force with the water line at WaterZ (relative to the centre of mass), before the weight.
double Lift(const TArray<FPontoon>& Pontoons, const TArray<double>& Share, double Coefficient, double MaxForce, double WaterZ)
{
	double Sum = 0.0;
	for (int32 I = 0; I < Pontoons.Num(); ++I)
	{
		const FPontoon& P = Pontoons[I];
		const double Depth = FMath::Clamp(WaterZ - (P.Local.Z - P.Radius), 0.0, 2.0 * P.Radius);
		Sum += FMath::Clamp(CapVolume(P.Radius, Depth) * Coefficient, 0.0, MaxForce) * Share[I];
	}
	return Sum;
}

void Span(const TArray<FPontoon>& Pontoons, double& OutLow, double& OutHigh)
{
	OutLow = TNumericLimits<double>::Max();
	OutHigh = -OutLow;
	for (const FPontoon& P : Pontoons)
	{
		OutLow = FMath::Min(OutLow, P.Local.Z - P.Radius);
		OutHigh = FMath::Max(OutHigh, P.Local.Z + P.Radius);
	}
}
} // namespace

double CapVolume(double Radius, double Depth)
{
	const double H = FMath::Clamp(Depth, 0.0, 2.0 * Radius);
	return PI / 3.0 * H * H * (3.0 * Radius - H);
}

TArray<double> Shares(const TArray<FPontoon>& Pontoons)
{
	const int32 N = Pontoons.Num();
	TArray<double> Out;
	Out.Init(N ? 1.0 / N : 0.0, N);
	if (N < 2)
	{
		return Out;
	}
	// Least-norm c with sum c = 1, sum c x = 0, sum c y = 0: c = A^T (A A^T)^-1 b. Collinear pontoons leave A A^T
	// singular: then balance along their line only.
	double S[3][3] = {};
	for (const FPontoon& P : Pontoons)
	{
		const double Row[3] = {1.0, P.Local.X, P.Local.Y};
		for (int32 R = 0; R < 3; ++R) for (int32 C = 0; C < 3; ++C) { S[R][C] += Row[R] * Row[C]; }
	}
	const double Det = S[0][0] * (S[1][1] * S[2][2] - S[1][2] * S[2][1]) - S[0][1] * (S[1][0] * S[2][2] - S[1][2] * S[2][0]) + S[0][2] * (S[1][0] * S[2][1] - S[1][1] * S[2][0]);
	const double Scale = FMath::Max(1.0, S[1][1] + S[2][2]);
	if (FMath::Abs(Det) > 1e-9 * Scale * Scale)
	{
		// The first column of the inverse is all that b = (1, 0, 0) needs.
		const double L0 = (S[1][1] * S[2][2] - S[1][2] * S[2][1]) / Det;
		const double L1 = -(S[1][0] * S[2][2] - S[1][2] * S[2][0]) / Det;
		const double L2 = (S[1][0] * S[2][1] - S[1][1] * S[2][0]) / Det;
		for (int32 I = 0; I < N; ++I)
		{
			Out[I] = L0 + L1 * Pontoons[I].Local.X + L2 * Pontoons[I].Local.Y;
		}
		return Out;
	}
	// Along the line through them (or none: all at one point, equal shares).
	FVector2D Axis(S[1][1] >= S[2][2] ? 1.0 : 0.0, S[1][1] >= S[2][2] ? 0.0 : 1.0);
	double SS = 0.0, S1 = 0.0;
	for (const FPontoon& P : Pontoons)
	{
		const double T = P.Local.X * Axis.X + P.Local.Y * Axis.Y;
		S1 += T;
		SS += T * T;
	}
	const double D = N * SS - S1 * S1;
	if (FMath::Abs(D) < 1e-9)
	{
		return Out;
	}
	for (int32 I = 0; I < N; ++I)
	{
		const double T = Pontoons[I].Local.X * Axis.X + Pontoons[I].Local.Y * Axis.Y;
		Out[I] = (SS - S1 * T) / D;
	}
	return Out;
}

FRest Rest(const TArray<FPontoon>& Pontoons, double Coefficient, double MaxBuoyantForce, double MassKg, double GravityCm)
{
	FRest Out;
	Out.Weight = MassKg * GravityCm;
	if (Pontoons.Num() == 0)
	{
		return Out;
	}
	const TArray<double> Share = Shares(Pontoons);
	for (const double S : Share)
	{
		Out.bStable &= S > 0.0;
	}
	double Low = 0.0, High = 0.0;
	Span(Pontoons, Low, High);
	Out.MaxForce = Lift(Pontoons, Share, Coefficient, MaxBuoyantForce, High);
	const double HalfLift = Lift(Pontoons, Share, 1.0, TNumericLimits<double>::Max(), 0.5 * (Low + High));
	Out.CoefficientToFloat = HalfLift > 0.0 ? Out.Weight / HalfLift : 0.0;
	Out.bFloats = Out.MaxForce >= Out.Weight && Out.Weight > 0.0;
	if (!Out.bFloats)
	{
		Out.WaterLineZ = High;
		Out.Submerged = 1.0;
		return Out;
	}
	double A = Low, B = High;
	for (int32 Step = 0; Step < 60; ++Step)
	{
		const double Mid = 0.5 * (A + B);
		(Lift(Pontoons, Share, Coefficient, MaxBuoyantForce, Mid) < Out.Weight ? A : B) = Mid;
	}
	Out.WaterLineZ = 0.5 * (A + B);
	Out.Submerged = High > Low ? (Out.WaterLineZ - Low) / (High - Low) : 0.0;
	return Out;
}

double CoefficientForDraft(const TArray<FPontoon>& Pontoons, double MassKg, double Draft, double GravityCm)
{
	double Low = 0.0, High = 0.0;
	Span(Pontoons, Low, High);
	const double Lifted = Lift(Pontoons, Shares(Pontoons), 1.0, TNumericLimits<double>::Max(), Low + Draft);
	return Lifted > 0.0 ? MassKg * GravityCm / Lifted : 0.0;
}
} // namespace McpBuoyancy
