// Copyright (c) 2025 EngineWire Contributors
//
// Szalinski's list solvers for the CAD decompiler (Public/McpEGraphCad.h): a list of vectors gets a closed form beside
// it when one gives every element within the tolerance. Each fit is least squares (affine and grid per component; the
// circle by Kasa's algebraic fit, then the angles affine), so hand-placed jitter does not spoil a pattern; rotations are
// unwrapped (a step past 180 degrees is taken the short way) before fitting, and compared as rotations.

#include "Core/EGraph/Cad/McpEGraphCadDetail.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpEGraphCadDetail
{
namespace
{
double Distance(const FVector& A, const FVector& B, EListKind Kind)
{
	return Kind == EListKind::Rotation ? AngleBetween(A, B) : FVector::Dist(A, B);
}

double WorstError(TConstArrayView<FVector> Values, TConstArrayView<FVector> Fit, EListKind Kind)
{
	double Worst = 0.0;
	for (int32 Index = 0; Index < Values.Num(); ++Index)
	{
		Worst = FMath::Max(Worst, Distance(Values[Index], Fit[Index], Kind));
	}
	return Worst;
}

// Each component moved by whole turns so that it steps less than half a turn from the one before.
TArray<FVector> Unwrapped(TConstArrayView<FVector> Values)
{
	TArray<FVector> Out(Values.GetData(), Values.Num());
	for (int32 Index = 1; Index < Out.Num(); ++Index)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Out[Index][Axis] -= 360.0 * FMath::RoundToDouble((Out[Index][Axis] - Out[Index - 1][Axis]) / 360.0);
		}
	}
	return Out;
}

// Solves the 3x3 system M x = R by Cramer's rule; false when M is singular.
bool Solve3(const double M[3][3], const double R[3], double X[3])
{
	auto Det = [](const double A[3][3])
	{
		return A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0])
			+ A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
	};
	const double D = Det(M);
	if (FMath::Abs(D) < 1e-12)
	{
		return false;
	}
	for (int32 Col = 0; Col < 3; ++Col)
	{
		double A[3][3];
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 K = 0; K < 3; ++K)
			{
				A[Row][K] = K == Col ? R[Row] : M[Row][K];
			}
		}
		X[Col] = Det(A) / D;
	}
	return true;
}

// Least squares v ~ a + i b + j c over the given (i, j) per element (j all 0 for an affine fit: then c is 0).
bool FitPlane(TConstArrayView<FVector> V, TConstArrayView<FIntPoint> At, FVector& A, FVector& B, FVector& C)
{
	const bool bGrid = At.ContainsByPredicate([](const FIntPoint& P) { return P.Y != 0; });
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double M[3][3] = {{0}}, R[3] = {0}, X[3] = {0};
		for (int32 Index = 0; Index < V.Num(); ++Index)
		{
			const double Row[3] = {1.0, double(At[Index].X), bGrid ? double(At[Index].Y) : 0.0};
			for (int32 P = 0; P < 3; ++P)
			{
				for (int32 Q = 0; Q < 3; ++Q)
				{
					M[P][Q] += Row[P] * Row[Q];
				}
				R[P] += Row[P] * V[Index][Axis];
			}
		}
		if (!bGrid)
		{
			M[2][2] = 1.0; // c is pinned to 0
		}
		if (!Solve3(M, R, X))
		{
			return false;
		}
		A[Axis] = X[0];
		B[Axis] = X[1];
		C[Axis] = X[2];
	}
	return true;
}

FMcpTerm Count(int32 N)
{
	return FMcpTerm::Num(N);
}

void TryPolar(TConstArrayView<FVector> V, double Tolerance, TArray<FSolved>& Out)
{
	// Kasa: x^2 + y^2 + D x + E y + F = 0 by least squares, in the plane z = mean z, about the points' mean: far from
	// the origin (a level's props sit kilometres out) x^2 + y^2 swamps the fit's normal equations in absolute terms.
	double M[3][3] = {{0}}, R[3] = {0}, X[3] = {0}, MeanZ = 0.0;
	FVector2D Mean(0.0, 0.0);
	for (const FVector& P : V)
	{
		Mean += FVector2D(P.X, P.Y) / V.Num();
	}
	for (const FVector& Point : V)
	{
		const FVector P(Point.X - Mean.X, Point.Y - Mean.Y, Point.Z);
		const double Row[3] = {P.X, P.Y, 1.0};
		for (int32 A = 0; A < 3; ++A)
		{
			for (int32 B = 0; B < 3; ++B)
			{
				M[A][B] += Row[A] * Row[B];
			}
			R[A] -= Row[A] * (P.X * P.X + P.Y * P.Y);
		}
		MeanZ += P.Z / V.Num();
	}
	if (!Solve3(M, R, X))
	{
		return;
	}
	const double Squared = X[0] * X[0] / 4.0 + X[1] * X[1] / 4.0 - X[2];
	const FVector Centre(Mean.X - X[0] / 2.0, Mean.Y - X[1] / 2.0, MeanZ);
	if (Squared <= 0.0)
	{
		return;
	}
	const double Radius = FMath::Sqrt(Squared);
	TArray<FVector> Angles;
	for (const FVector& P : V)
	{
		Angles.Add(FVector(FMath::RadiansToDegrees(FMath::Atan2(P.Y - Centre.Y, P.X - Centre.X)), 0.0, 0.0));
	}
	Angles = Unwrapped(Angles);
	TArray<FIntPoint> At;
	for (int32 Index = 0; Index < V.Num(); ++Index)
	{
		At.Add(FIntPoint(Index, 0));
	}
	FVector T0, Dt, Unused;
	if (!FitPlane(Angles, At, T0, Dt, Unused))
	{
		return;
	}
	// A circle only where the points bend away from their chord by well over the tolerance: a flatter arc is a line in
	// noise (a huge circle through a jittered row), and the line is the model to keep.
	const double Sweep = FMath::DegreesToRadians(FMath::Abs(Dt.X) * (V.Num() - 1));
	const double Sagitta = Radius * (1.0 - FMath::Cos(FMath::Min(Sweep, UE_DOUBLE_PI) / 2.0));
	if (Sagitta <= 4.0 * Tolerance)
	{
		return;
	}
	TArray<FVector> Fit;
	for (int32 Index = 0; Index < V.Num(); ++Index)
	{
		const double Theta = FMath::DegreesToRadians(T0.X + Index * Dt.X);
		Fit.Add(Centre + Radius * FVector(FMath::Cos(Theta), FMath::Sin(Theta), 0.0));
	}
	const double Error = WorstError(V, Fit, EListKind::Position);
	if (Error <= Tolerance)
	{
		Out.Add({FMcpTerm::Make(Polar, {Count(V.Num()), VecTerm(Centre), FMcpTerm::Num(Radius), FMcpTerm::Num(T0.X), FMcpTerm::Num(Dt.X)}), Error});
	}
}
} // namespace

TArray<FSolved> Solve(TConstArrayView<FVector> Values, EListKind Kind, double Tolerance, int32 MinRun)
{
	TArray<FSolved> Out;
	const int32 N = Values.Num();
	if (N < FMath::Max(MinRun, 2))
	{
		return Out;
	}
	TArray<FVector> Repeated;
	Repeated.Init(Values[0], N);
	const double RepError = WorstError(Values, Repeated, Kind);
	if (RepError <= Tolerance)
	{
		Out.Add({FMcpTerm::Make(Rep, {Count(N), VecTerm(Values[0])}), RepError});
		return Out; // nothing shorter
	}
	const TArray<FVector> Fitted = Kind == EListKind::Rotation ? Unwrapped(Values) : TArray<FVector>(Values.GetData(), N);
	// Affine, then each grid shape n x m (rows of m, row-major) for positions.
	for (int32 Cols = 1; Cols <= N / 2; ++Cols)
	{
		const int32 Rows = N / Cols;
		if (Rows * Cols != N || (Cols > 1 && (Kind != EListKind::Position || Rows < 2)))
		{
			continue;
		}
		TArray<FIntPoint> At;
		for (int32 Index = 0; Index < N; ++Index)
		{
			At.Add(Cols == 1 ? FIntPoint(Index, 0) : FIntPoint(Index / Cols, Index % Cols));
		}
		FVector A, B, C;
		if (!FitPlane(Fitted, At, A, B, C))
		{
			continue;
		}
		TArray<FVector> Fit;
		for (const FIntPoint& P : At)
		{
			Fit.Add(A + P.X * B + P.Y * C);
		}
		const double Error = WorstError(Values, Fit, Kind);
		if (Error <= Tolerance)
		{
			Out.Add({Cols == 1 ? FMcpTerm::Make(Tab, {Count(N), VecTerm(A), VecTerm(B)})
				: FMcpTerm::Make(Tab2, {Count(Rows), Count(Cols), VecTerm(A), VecTerm(B), VecTerm(C)}), Error});
		}
	}
	if (Kind == EListKind::Position && N >= FMath::Max(MinRun, 3))
	{
		TryPolar(Values, Tolerance, Out);
	}
	return Out;
}
} // namespace McpEGraphCadDetail
