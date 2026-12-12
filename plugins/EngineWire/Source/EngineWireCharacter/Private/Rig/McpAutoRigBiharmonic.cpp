// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRigWeights.h"

#include "Async/ParallelFor.h"
#include "HAL/PlatformTime.h"

#if MCP_HAS_EIGEN_HEADERS
#ifndef EIGEN_MPL2_ONLY
#define EIGEN_MPL2_ONLY
#endif
PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace McpAutoRig
{
bool SolveCellWeights(const FSolidGrid& Grid, const FHandleCells& Cells, const FWeightOptions& Options, TArray<TArray<float>>& CellWeight, FWeightResult& Out,
	FString& OutError, FString& OutCode)
{
	using FSparse = Eigen::SparseMatrix<double>;
	using FVec = Eigen::VectorXd;
	const int32 NU = Grid.Cells.Num();
	const TArray<int32>& Owner = Cells.Owner;
	const TArray<int32>& FreeIndex = Cells.FreeIndex;
	const TArray<int32>& FixedIndex = Cells.FixedIndex;
	const TArray<int32>& HandleBones = Cells.HandleBones;
	const TArray<int32>& Kept = Cells.Kept;
	const TArray<int32>& KeptIndex = Cells.KeptIndex;
	const int32 NFree = Cells.NFree, NFixed = Cells.NFixed;
	// The graph Laplacian over joined cells (Neumann at the surface), and the biharmonic energy Q = L L.
	const double Start = FPlatformTime::Seconds();
	FSparse Lap(Kept.Num(), Kept.Num());
	{
		std::vector<Eigen::Triplet<double>> T;
		T.reserve(Kept.Num() * 7);
		for (int32 K = 0; K < Kept.Num(); ++K)
		{
			const TArray<int32>& Ns = Grid.Neighbours[Kept[K]];
			T.emplace_back(K, K, double(Ns.Num()));
			for (int32 N : Ns) T.emplace_back(K, KeptIndex[N], -1.0);
		}
		Lap.setFromTriplets(T.begin(), T.end());
	}
	const FSparse Q = (Lap * Lap).pruned();
	// Split into free and fixed blocks.
	FSparse Qff(NFree, NFree), Qfc(NFree, NFixed);
	{
		std::vector<Eigen::Triplet<double>> Tff, Tfc;
		for (int32 Col = 0; Col < Q.outerSize(); ++Col)
		{
			const int32 UC = Kept[Col];
			for (FSparse::InnerIterator It(Q, Col); It; ++It)
			{
				const int32 UR = Kept[It.row()];
				if (FreeIndex[UR] == INDEX_NONE) continue;
				if (FreeIndex[UC] != INDEX_NONE) Tff.emplace_back(FreeIndex[UR], FreeIndex[UC], It.value());
				else Tfc.emplace_back(FreeIndex[UR], FixedIndex[UC], It.value());
			}
		}
		Qff.setFromTriplets(Tff.begin(), Tff.end());
		Qfc.setFromTriplets(Tfc.begin(), Tfc.end());
	}
	double MeanDiag = 0.0;
	for (int32 I = 0; I < NFree; ++I) MeanDiag += Qff.coeff(I, I);
	MeanDiag = NFree ? MeanDiag / NFree : 1.0;
	const double Rho = 0.1 * MeanDiag;
	Eigen::SimplicialLDLT<FSparse> Exact, Admm;
	if (NFree > 0)
	{
		Exact.compute(Qff);
		FSparse Shifted = Qff;
		for (int32 I = 0; I < NFree; ++I) Shifted.coeffRef(I, I) += Rho;
		Admm.compute(Shifted);
		if (Exact.info() != Eigen::Success || Admm.info() != Eigen::Success)
		{
			OutError = TEXT("the biharmonic system could not be factored");
			OutCode = TEXT("SOLVE_FAILED");
			return false;
		}
	}
	Out.FactorSeconds = FPlatformTime::Seconds() - Start;
	// One bounded weight function per handle, in parallel over one factorization.
	const int32 NH = HandleBones.Num();
	CellWeight.SetNum(NH);
	TArray<int32> Iterations;
	Iterations.SetNumZeroed(NH);
	TArray<double> Violation, Residual;
	Violation.SetNumZeroed(NH);
	Residual.SetNumZeroed(NH);
	const double SolveStart = FPlatformTime::Seconds();
	ParallelFor(NH, [&](int32 H)
	{
		const int32 Bone = HandleBones[H];
		FVec C = FVec::Zero(NFixed);
		for (int32 U = 0; U < NU; ++U)
		{
			if (FixedIndex[U] != INDEX_NONE && Owner[U] == Bone) C[FixedIndex[U]] = 1.0;
		}
		FVec X;
		if (NFree > 0)
		{
			const FVec G = Qfc * C;
			X = Exact.solve(-G);
			double Worst = 0.0;
			for (int32 I = 0; I < NFree; ++I) Worst = FMath::Max(Worst, FMath::Max(X[I] - 1.0, -X[I]));
			Violation[H] = Worst;
			if (Worst > Options.Tolerance)
			{
				// ADMM on min 1/2 x'Qx + g'x subject to 0 <= x <= 1, warm-started from the clamped exact solution.
				FVec Z = X.cwiseMax(0.0).cwiseMin(1.0);
				FVec U = FVec::Zero(NFree);
				int32 It = 0;
				double R = 0.0;
				for (; It < Options.MaxIterations; ++It)
				{
					X = Admm.solve(Rho * (Z - U) - G);
					const FVec ZNew = (X + U).cwiseMax(0.0).cwiseMin(1.0);
					U += X - ZNew;
					R = (X - ZNew).lpNorm<Eigen::Infinity>();
					const double S = (ZNew - Z).lpNorm<Eigen::Infinity>();
					Z = ZNew;
					if (R < Options.Tolerance && S < Options.Tolerance) break;
				}
				X = Z;
				Iterations[H] = It + 1;
				Residual[H] = R;
			}
		}
		TArray<float>& W = CellWeight[H];
		W.Init(0.0f, NU);
		for (int32 U = 0; U < NU; ++U)
		{
			if (FixedIndex[U] != INDEX_NONE) W[U] = Owner[U] == Bone ? 1.0f : 0.0f;
			else if (FreeIndex[U] != INDEX_NONE) W[U] = float(FMath::Clamp(X[FreeIndex[U]], 0.0, 1.0));
		}
	});
	Out.SolveSeconds = FPlatformTime::Seconds() - SolveStart;
	for (int32 H = 0; H < NH; ++H)
	{
		Out.MaxIterationsUsed = FMath::Max(Out.MaxIterationsUsed, Iterations[H]);
		Out.MaxBoundViolation = FMath::Max(Out.MaxBoundViolation, Violation[H]);
		Out.MaxResidual = FMath::Max(Out.MaxResidual, Residual[H]);
	}
	return true;
}
} // namespace McpAutoRig
#else
namespace McpAutoRig
{
bool SolveCellWeights(const FSolidGrid& Grid, const FHandleCells& Cells, const FWeightOptions& Options, TArray<TArray<float>>& CellWeight, FWeightResult& Out,
	FString& OutError, FString& OutCode)
{
	// The weights solve a sparse system with Eigen, whose headers (Eigen/Sparse ...) this engine install does not ship.
	OutCode = TEXT("FEATURE_UNAVAILABLE");
	OutError = TEXT("Bounded biharmonic weights need Eigen's sparse solver, whose headers this engine install does not ship");
	return false;
}
} // namespace McpAutoRig
#endif
