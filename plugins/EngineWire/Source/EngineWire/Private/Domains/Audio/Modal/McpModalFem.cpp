// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalElement.h"

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Dense>
#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace McpModalFem
{
namespace
{
using FDense = Eigen::MatrixXd;
using FVec = Eigen::VectorXd;
using FSparse = Eigen::SparseMatrix<double>;
} // namespace

const TArray<FMaterial>& Materials()
{
    static const TArray<FMaterial> Table = {
        {TEXT("steel"), 200e9, 0.29, 7800.0, 1e-4},
        {TEXT("aluminium"), 72e9, 0.34, 2700.0, 1e-4},
        {TEXT("brass"), 95e9, 0.36, 8500.0, 1e-3},
        {TEXT("copper"), 125e9, 0.35, 8900.0, 2e-3},
        {TEXT("lead"), 17e9, 0.44, 11300.0, 1.5e-2},
        {TEXT("glass"), 60e9, 0.24, 2500.0, 1e-3},
        {TEXT("concrete"), 26e9, 0.2, 2300.0, 5e-3},
        {TEXT("brick"), 16e9, 0.15, 1900.0, 1e-2},
        {TEXT("wood"), 10e9, 0.3, 700.0, 1e-2},
        {TEXT("plywood"), 5.4e9, 0.3, 600.0, 1.3e-2},
        {TEXT("acrylic"), 5.6e9, 0.35, 1150.0, 3e-2},
    };
    return Table;
}

const FMaterial* FindMaterial(const FString& Name)
{
    return Materials().FindByPredicate([&](const FMaterial& Material) { return Material.Name.Equals(Name, ESearchCase::IgnoreCase); });
}

int32 FVoxels::Count() const
{
    int32 Out = 0;
    for (const bool bSolid : Solid)
    {
        Out += bSolid ? 1 : 0;
    }
    return Out;
}

bool Solve(const FVoxels& Voxels, const FMaterial& Material, int32 Count, FResult& Out, FString& OutError)
{
    Out = FResult();
    if (Voxels.SizeM <= 0.0 || Voxels.Count() == 0 || Material.YoungPa <= 0.0 || Material.DensityKgM3 <= 0.0)
    {
        OutError = TEXT("Nothing solid to vibrate.");
        return false;
    }
    // Nodes: the corners solid voxels use, numbered compactly.
    const int32 NX = Voxels.X + 1, NY = Voxels.Y + 1;
    TMap<int32, int32> NodeOf;
    TArray<int32> Elements; // 8 node indices per solid voxel
    TArray<double> Shares;  // the share of each inside the body
    for (int32 K = 0; K < Voxels.Z; ++K)
    {
        for (int32 J = 0; J < Voxels.Y; ++J)
        {
            for (int32 I = 0; I < Voxels.X; ++I)
            {
                if (!Voxels.IsSolid(I, J, K))
                {
                    continue;
                }
                Shares.Add(Voxels.Fill.Num() > 0 ? double(Voxels.Fill[(K * Voxels.Y + J) * Voxels.X + I]) : 1.0);
                for (int32 A = 0; A < 8; ++A)
                {
                    const FIntVector Corner(I + (A & 1), J + ((A >> 1) & 1), K + ((A >> 2) & 1));
                    const int32 Key = (Corner.Z * NY + Corner.Y) * NX + Corner.X;
                    int32* Found = NodeOf.Find(Key);
                    if (!Found)
                    {
                        Found = &NodeOf.Add(Key, Out.Nodes.Num());
                        Out.Nodes.Add(Corner);
                    }
                    Elements.Add(*Found);
                }
            }
        }
    }
    const int32 Nodes = Out.Nodes.Num(), Dofs = 3 * Nodes;
    Out.Dofs = Dofs;
    const FDense Ke = CubeStiffness(Voxels.SizeM, Material.YoungPa, Material.Poisson);
    const double CornerMass = Material.DensityKgM3 * FMath::Pow(Voxels.SizeM, 3.0) / 8.0;
    FVec Mass = FVec::Zero(Dofs);
    std::vector<Eigen::Triplet<double>> Entries;
    Entries.reserve(size_t(Elements.Num() / 8) * 576);
    for (int32 E = 0; E < Elements.Num(); E += 8)
    {
        const double Share = Shares[E / 8];
        for (int32 A = 0; A < 8; ++A)
        {
            for (int32 C = 0; C < 3; ++C)
            {
                Mass(3 * Elements[E + A] + C) += Share * CornerMass;
                for (int32 B = 0; B < 8; ++B)
                {
                    for (int32 D = 0; D < 3; ++D)
                    {
                        Entries.emplace_back(3 * Elements[E + A] + C, 3 * Elements[E + B] + D, Share * Ke(3 * A + C, 3 * B + D));
                    }
                }
            }
        }
    }
    Out.MassKg = Mass.sum() / 3.0;
    FSparse Stiffness(Dofs, Dofs);
    Stiffness.setFromTriplets(Entries.begin(), Entries.end());
    Entries.clear();
    Entries.shrink_to_fit();

    // Shift below zero so the rigid modes are inside the spectrum and K - sigma M is positive definite.
    const double Sigma = -FMath::Square(2.0 * PI * 1.0);
    FSparse Shifted = Stiffness;
    for (int32 I = 0; I < Dofs; ++I)
    {
        Shifted.coeffRef(I, I) -= Sigma * Mass(I);
    }
    Eigen::SimplicialLDLT<FSparse> Factor(Shifted);
    if (Factor.info() != Eigen::Success)
    {
        OutError = TEXT("The shifted stiffness could not be factored.");
        return false;
    }
    const FVec Root = Mass.cwiseSqrt();
    auto Apply = [&](const FVec& V) -> FVec { return Root.cwiseProduct(Factor.solve(Root.cwiseProduct(V))); };

    // The free body's rigid motions (three translations, three rotations: no strain, so no stiffness) are known
    // exactly and kept out of the Krylov space, so every Ritz pair is an elastic mode however low it rings.
    const FDense Rigid = RigidBasis(Out.Nodes, Root);
    Out.RigidModes = int32(Rigid.cols());
    auto Deflate = [&Rigid](FVec& V) { V -= Rigid * (Rigid.transpose() * V); };
    const int32 Elastic = Dofs - Out.RigidModes;
    if (Elastic <= 0)
    {
        OutError = TEXT("The body has no elastic modes to solve.");
        return false;
    }
    // Lanczos with full reorthogonalization, grown until the wanted Ritz pairs converge.
    const int32 Wanted = FMath::Min(Count, Elastic);
    const int32 MaxSteps = FMath::Min(Elastic, FMath::Max(4 * Wanted + 40, 60));
    FDense Basis(Dofs, MaxSteps);
    TArray<double> Alpha, Beta;
    FVec Q(Dofs);
    for (int32 I = 0; I < Dofs; ++I)
    {
        Q(I) = 1.0 + 0.5 * FMath::Sin(1.7 * I); // not orthogonal to any elastic mode
    }
    Deflate(Q);
    Q.normalize();
    Eigen::SelfAdjointEigenSolver<FDense> Ritz;
    int32 Steps = 0;
    bool bConverged = false;
    double BetaLast = 0.0;
    while (Steps < MaxSteps)
    {
        Basis.col(Steps) = Q;
        FVec W = Apply(Q);
        const double A = Q.dot(W);
        W -= A * Q;
        if (Steps > 0)
        {
            W -= Beta.Last() * Basis.col(Steps - 1);
        }
        for (int32 Pass = 0; Pass < 2; ++Pass) // twice is enough (Kahan, Parlett)
        {
            Deflate(W);
            W -= Basis.leftCols(Steps + 1) * (Basis.leftCols(Steps + 1).transpose() * W);
        }
        Alpha.Add(A);
        BetaLast = W.norm();
        ++Steps;
        if (Steps >= Wanted && (Steps % 10 == 0 || Steps == MaxSteps || BetaLast < 1e-14))
        {
            FDense T = FDense::Zero(Steps, Steps);
            for (int32 I = 0; I < Steps; ++I)
            {
                T(I, I) = Alpha[I];
                if (I + 1 < Steps)
                {
                    T(I, I + 1) = T(I + 1, I) = Beta[I];
                }
            }
            Ritz.compute(T);
            // Largest theta are the eigenvalues nearest sigma; each converged when its residual is small.
            bConverged = true;
            for (int32 I = 0; I < Wanted; ++I)
            {
                const int32 Index = Steps - 1 - I;
                const double Theta = Ritz.eigenvalues()(Index);
                if (FMath::Abs(BetaLast * Ritz.eigenvectors()(Steps - 1, Index)) > 1e-9 * FMath::Abs(Theta))
                {
                    bConverged = false;
                    break;
                }
            }
            if (bConverged || BetaLast < 1e-14)
            {
                break;
            }
        }
        if (BetaLast < 1e-14)
        {
            break;
        }
        Beta.Add(BetaLast);
        Q = W / BetaLast;
    }
    if (!bConverged)
    {
        OutError = FString::Printf(TEXT("Lanczos did not converge on %d modes in %d steps."), Wanted, Steps);
        return false;
    }
    for (int32 I = 0; I < Wanted; ++I)
    {
        const int32 Index = Steps - 1 - I;
        const double Lambda = Sigma + 1.0 / Ritz.eigenvalues()(Index);
        const double Hz = Lambda > 0.0 ? FMath::Sqrt(Lambda) / (2.0 * PI) : 0.0;
        const FVec Y = Basis.leftCols(Steps) * Ritz.eigenvectors().col(Index);
        const FVec Phi = Y.cwiseQuotient(Root);
        const FVec Residual = Stiffness * Phi - Lambda * Mass.cwiseProduct(Phi);
        Out.LargestResidual = FMath::Max(Out.LargestResidual, Residual.norm() / FMath::Max((Lambda * Mass.cwiseProduct(Phi)).norm(), 1e-30));
        FMode Mode;
        Mode.Hz = Hz;
        Mode.Shape.SetNumUninitialized(Nodes);
        for (int32 N = 0; N < Nodes; ++N)
        {
            Mode.Shape[N] = FVector3d(Phi(3 * N), Phi(3 * N + 1), Phi(3 * N + 2));
        }
        Out.Modes.Add(MoveTemp(Mode));
    }
    return true;
}
} // namespace McpModalFem

#endif
