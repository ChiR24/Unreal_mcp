// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingLine.h"

namespace McpRacingLine
{
namespace
{
// Curvature squared times length at sample I of the line (its share of the bending energy).
double Bend(const TArray<FVector2D>& P, int32 I)
{
	const int32 N = P.Num();
	const FVector2D& A = P[(I + N - 1) % N];
	const FVector2D& B = P[I];
	const FVector2D& C = P[(I + 1) % N];
	const double Kappa = Curvature(A, B, C);
	return Kappa * Kappa * 0.5 * ((B - A).Size() + (C - B).Size());
}

double Energy(const TArray<FVector2D>& P)
{
	double Sum = 0.0;
	for (int32 I = 0; I < P.Num(); ++I)
	{
		Sum += Bend(P, I);
	}
	return Sum;
}

} // namespace

TArray<FVector2D> Normals(const TArray<FVector2D>& Centre)
{
	const int32 N = Centre.Num();
	TArray<FVector2D> Out;
	Out.SetNum(N);
	for (int32 I = 0; I < N; ++I)
	{
		const FVector2D Tangent = (Centre[(I + 1) % N] - Centre[(I + N - 1) % N]).GetSafeNormal();
		Out[I] = FVector2D(-Tangent.Y, Tangent.X);
	}
	return Out;
}

double Curvature(const FVector2D& A, const FVector2D& B, const FVector2D& C)
{
	const double Denominator = (B - A).Size() * (C - B).Size() * (C - A).Size();
	return Denominator > 1e-9 ? 2.0 * Cross(B - A, C - B) / Denominator : 0.0;
}

FLine Through(const FTrack& Track, const TArray<double>& Offset)
{
	const TArray<FVector2D> Normal = Normals(Track.Centre);
	FLine Line;
	Line.Offset = Offset;
	Line.Points.SetNum(Track.Centre.Num());
	for (int32 I = 0; I < Track.Centre.Num(); ++I)
	{
		Line.Points[I] = Track.Centre[I] + Offset[I] * Normal[I];
	}
	Line.Energy = Energy(Line.Points);
	return Line;
}

FLine Solve(const FTrack& Track, int32 MaxIterations)
{
	const int32 N = Track.Centre.Num();
	// Start on the centre where it is free, else at the nearest free side (a wall can close one side past the centre).
	TArray<double> Offset;
	Offset.SetNum(N);
	for (int32 I = 0; I < N; ++I)
	{
		Offset[I] = FMath::Clamp(0.0, -Track.Right[I], Track.Left[I]);
	}
	if (N < 5)
	{
		return Through(Track, Offset);
	}
	const TArray<FVector2D> Normal = Normals(Track.Centre);
	TArray<FVector2D> P = Track.Centre;
	const auto Place = [&](const TArray<double>& Values)
	{
		for (int32 I = 0; I < N; ++I)
		{
			P[I] = Track.Centre[I] + Values[I] * Normal[I];
		}
	};
	Place(Offset);
	// Row I of the residual sqrt(length) x curvature, whose squares sum to the energy, and its derivatives in offsets I-1,
	// I and I+1 (central differences of the whole residual, the length weight included, so the step is Gauss-Newton on
	// the energy itself).
	TArray<double> Residual, Jac;
	Residual.SetNum(N);
	Jac.SetNum(3 * N);
	const auto Row = [](const FVector2D& A, const FVector2D& B, const FVector2D& C)
	{
		return FMath::Sqrt(0.5 * ((B - A).Size() + (C - B).Size())) * Curvature(A, B, C);
	};
	const auto Linearise = [&]()
	{
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Prev = (I + N - 1) % N, Next = (I + 1) % N;
			Residual[I] = Row(P[Prev], P[I], P[Next]);
			const int32 Cols[3] = {Prev, I, Next};
			for (int32 K = 0; K < 3; ++K)
			{
				const FVector2D Saved = P[Cols[K]];
				P[Cols[K]] = Saved + Normal[Cols[K]];
				const double Up = Row(P[Prev], P[I], P[Next]);
				P[Cols[K]] = Saved - Normal[Cols[K]];
				const double Down = Row(P[Prev], P[I], P[Next]);
				P[Cols[K]] = Saved;
				Jac[3 * I + K] = 0.5 * (Up - Down);
			}
		}
	};
	// y = (J^T J + Damping) x over the free offsets (x is zero elsewhere).
	const auto Apply = [&](const TArray<double>& X, const TArray<bool>& Free, double Damping, TArray<double>& Y)
	{
		Y.Init(0.0, N);
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Cols[3] = {(I + N - 1) % N, I, (I + 1) % N};
			const double Row = Jac[3 * I] * X[Cols[0]] + Jac[3 * I + 1] * X[Cols[1]] + Jac[3 * I + 2] * X[Cols[2]];
			for (int32 K = 0; K < 3; ++K)
			{
				Y[Cols[K]] += Jac[3 * I + K] * Row;
			}
		}
		for (int32 I = 0; I < N; ++I)
		{
			Y[I] = Free[I] ? Y[I] + Damping * X[I] : 0.0;
		}
	};
	double Current = Energy(P);
	double Damping = -1.0, FirstDamping = 1.0;
	int32 Iteration = 0;
	TArray<double> Gradient, Step, R, D, AD, Trial;
	TArray<bool> Free;
	for (; Iteration < MaxIterations; ++Iteration)
	{
		Linearise();
		Gradient.Init(0.0, N);
		double Diagonal = 0.0;
		for (int32 I = 0; I < N; ++I)
		{
			const int32 Cols[3] = {(I + N - 1) % N, I, (I + 1) % N};
			for (int32 K = 0; K < 3; ++K)
			{
				Gradient[Cols[K]] += Jac[3 * I + K] * Residual[I];
				Diagonal += Jac[3 * I + K] * Jac[3 * I + K];
			}
		}
		if (Damping < 0.0)
		{
			Damping = FirstDamping = 1e-3 * Diagonal / N;
		}
		Free.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			const bool bAtLow = Offset[I] <= -Track.Right[I] + 1e-6, bAtHigh = Offset[I] >= Track.Left[I] - 1e-6;
			Free[I] = !(bAtLow && Gradient[I] > 0.0) && !(bAtHigh && Gradient[I] < 0.0) && Track.Left[I] + Track.Right[I] > 1e-6;
		}
		// Conjugate gradients on (J^T J + Damping) Step = -Gradient.
		Step.Init(0.0, N);
		R.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			R[I] = Free[I] ? -Gradient[I] : 0.0;
		}
		D = R;
		double RR = 0.0;
		for (const double V : R) { RR += V * V; }
		const double Stop = RR * 1e-16;
		for (int32 Inner = 0; Inner < 4 * N && RR > Stop; ++Inner)
		{
			Apply(D, Free, Damping, AD);
			double DAD = 0.0;
			for (int32 I = 0; I < N; ++I) { DAD += D[I] * AD[I]; }
			if (DAD <= 0.0) { break; }
			const double Alpha = RR / DAD;
			double Next = 0.0;
			for (int32 I = 0; I < N; ++I) { Step[I] += Alpha * D[I]; R[I] -= Alpha * AD[I]; Next += R[I] * R[I]; }
			for (int32 I = 0; I < N; ++I) { D[I] = R[I] + Next / RR * D[I]; }
			RR = Next;
		}
		Trial.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			Trial[I] = FMath::Clamp(Offset[I] + Step[I], -Track.Right[I], Track.Left[I]);
		}
		Place(Trial);
		const double Tried = Energy(P);
		// Converged when an accepted step no longer lowers the energy by a part in a billion, or no damping finds a lower
		// one. (A step-size test stops too soon: the line's slow modes, such as moving out on a long bend, take many small
		// steps.)
		if (Tried < Current)
		{
			const double Gain = Current - Tried;
			Offset = Trial;
			Current = Tried;
			Damping /= 3.0;
			if (Gain < 1e-9 * Current)
			{
				break;
			}
		}
		else
		{
			Place(Offset);
			Damping *= 4.0;
			if (Damping > 1e12 * FirstDamping)
			{
				break;
			}
		}
	}
	FLine Line = Through(Track, Offset);
	Line.Iterations = FMath::Min(Iteration + 1, MaxIterations); // the loop ran out at MaxIterations
	return Line;
}
} // namespace McpRacingLine
