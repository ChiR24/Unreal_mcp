// Copyright (c) 2025 EngineWire Contributors

#include "Stylized/McpStylized.h"

#include "Algo/Sort.h"

#if MCP_HAS_EIGEN_HEADERS
PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Dense>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END
#else
#include "McpJacobi3.h"
#endif

namespace McpStylized
{
double Bernstein(int32 N, int32 I, double X)
{
	if (I < 0 || I > N) return 0.0;
	double Binomial = 1.0;
	for (int32 K = 1; K <= I; ++K) Binomial = Binomial * (N - I + K) / K;
	return Binomial * FMath::Pow(X, double(I)) * FMath::Pow(1.0 - X, double(N - I));
}

FVector3d FLattice::Local(const FVector3d& P) const
{
	const FVector3d D = P - Origin;
	return FVector3d((D | Edge[0]) / Edge[0].SizeSquared(), (D | Edge[1]) / Edge[1].SizeSquared(), (D | Edge[2]) / Edge[2].SizeSquared());
}

TArray<FIntVector> FLattice::Movable() const
{
	TArray<FIntVector> Out;
	for (int32 I = Frozen; I < Points[0] - Frozen; ++I)
	{
		for (int32 J = Frozen; J < Points[1] - Frozen; ++J)
		{
			for (int32 K = Frozen; K < Points[2] - Frozen; ++K) Out.Add(FIntVector(I, J, K));
		}
	}
	return Out;
}

FVector3d FLattice::Deform(const FVector3d& L, TFunctionRef<FVector3d(const FIntVector&)> Offset) const
{
	FVector3d Sum = FVector3d::ZeroVector;
	for (int32 I = 0; I < Points[0]; ++I)
	{
		const double BI = Bernstein(Points[0] - 1, I, L.X);
		for (int32 J = 0; J < Points[1]; ++J)
		{
			const double BJ = BI * Bernstein(Points[1] - 1, J, L.Y);
			for (int32 K = 0; K < Points[2]; ++K)
			{
				const double W = BJ * Bernstein(Points[2] - 1, K, L.Z);
				const FIntVector Index(I, J, K);
				const FVector3d Rest = Origin + Edge[0] * (double(I) / (Points[0] - 1)) + Edge[1] * (double(J) / (Points[1] - 1)) + Edge[2] * (double(K) / (Points[2] - 1));
				Sum += W * (Rest + Offset(Index));
			}
		}
	}
	return Sum;
}

FLattice FitBox(const TArray<FVector3d>& Points, double Padding)
{
	FLattice L;
	if (Points.Num() == 0) return L;
	FVector3d Mean = FVector3d::ZeroVector;
	for (const FVector3d& P : Points) Mean += P;
	Mean /= Points.Num();
	FVector3d Axis[3];
#if MCP_HAS_EIGEN_HEADERS
	Eigen::Matrix3d Cov = Eigen::Matrix3d::Zero();
	for (const FVector3d& P : Points)
	{
		const Eigen::Vector3d D(P.X - Mean.X, P.Y - Mean.Y, P.Z - Mean.Z);
		Cov += D * D.transpose();
	}
	const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> Solver(Cov);
	for (int32 A = 0; A < 3; ++A)
	{
		// Largest spread first; a right-handed frame.
		const Eigen::Vector3d V = Solver.eigenvectors().col(2 - A);
		Axis[A] = FVector3d(V.x(), V.y(), V.z()).GetSafeNormal();
	}
#else
	// An engine install without Eigen's headers: the same principal axes by Jacobi rotations.
	double Cov[3][3] = {};
	for (const FVector3d& P : Points)
	{
		const FVector3d D = P - Mean;
		for (int32 I = 0; I < 3; ++I)
		{
			for (int32 J = 0; J < 3; ++J) Cov[I][J] += D[I] * D[J];
		}
	}
	double Spread[3], V[3][3];
	McpCharMath::Jacobi3(Cov, Spread, V);
	int32 Order[3] = {0, 1, 2};
	Algo::Sort(Order, [&Spread](int32 X, int32 Y) { return Spread[X] > Spread[Y]; });
	for (int32 A = 0; A < 3; ++A)
	{
		// Largest spread first; a right-handed frame.
		Axis[A] = FVector3d(V[0][Order[A]], V[1][Order[A]], V[2][Order[A]]).GetSafeNormal();
	}
#endif
	Axis[2] = (Axis[0] ^ Axis[1]).GetSafeNormal();
	FVector3d Lo(1e300), Hi(-1e300);
	for (const FVector3d& P : Points)
	{
		for (int32 A = 0; A < 3; ++A)
		{
			const double X = (P - Mean) | Axis[A];
			Lo[A] = FMath::Min(Lo[A], X);
			Hi[A] = FMath::Max(Hi[A], X);
		}
	}
	L.Origin = Mean;
	for (int32 A = 0; A < 3; ++A)
	{
		const double Size = FMath::Max(Hi[A] - Lo[A], 1e-3);
		const double Grow = Padding * Size;
		L.Origin += Axis[A] * (Lo[A] - Grow);
		L.Edge[A] = Axis[A] * (Size + 2.0 * Grow);
	}
	return L;
}

TArray<FVector3f> BasisMorph(const FLattice& L, const TArray<FVector3d>& Rest, const FIntVector& Point, int32 Axis)
{
	TArray<FVector3f> Out;
	Out.Init(FVector3f::ZeroVector, Rest.Num());
	const FVector3d Move = L.Edge[Axis].GetSafeNormal() * L.Spacing(Axis);
	for (int32 V = 0; V < Rest.Num(); ++V)
	{
		const FVector3d S = L.Local(Rest[V]);
		if (S.X < 0.0 || S.X > 1.0 || S.Y < 0.0 || S.Y > 1.0 || S.Z < 0.0 || S.Z > 1.0) continue;
		const double W = Bernstein(L.Points[0] - 1, Point.X, S.X) * Bernstein(L.Points[1] - 1, Point.Y, S.Y) * Bernstein(L.Points[2] - 1, Point.Z, S.Z);
		if (W > 1e-7) Out[V] = FVector3f(W * Move);
	}
	return Out;
}

FName MorphName(const FLattice& L, const FIntVector& Point, int32 Axis)
{
	static const TCHAR* Axes[3] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
	return FName(*FString::Printf(TEXT("FFD_%s_%d_%d_%d_%s"), *L.Name, Point.X, Point.Y, Point.Z, Axes[Axis]));
}

} // namespace McpStylized
