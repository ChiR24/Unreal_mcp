// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalElement.h"

namespace McpModalFem
{
namespace
{
using FDense = Eigen::MatrixXd;
} // namespace

Eigen::MatrixXd CubeStiffness(double Size, double Young, double Poisson)
{
    const double Lambda = Young * Poisson / ((1.0 + Poisson) * (1.0 - 2.0 * Poisson)), Mu = Young / (2.0 * (1.0 + Poisson));
    FDense D = FDense::Zero(6, 6);
    for (int32 I = 0; I < 3; ++I)
    {
        for (int32 J = 0; J < 3; ++J)
        {
            D(I, J) = Lambda;
        }
        D(I, I) = Lambda + 2.0 * Mu;
        D(I + 3, I + 3) = Mu;
    }
    const double Gauss = 1.0 / FMath::Sqrt(3.0), Scale = 2.0 / Size; // d(xi)/dx
    const double Weight = Size * Size * Size / 8.0;                   // det J for each of the eight points (weights 1)
    FDense Kuu = FDense::Zero(24, 24), Kua = FDense::Zero(24, 9), Kaa = FDense::Zero(9, 9);
    for (int32 P = 0; P < 8; ++P)
    {
        const double Xi[3] = {(P & 1 ? 1.0 : -1.0) * Gauss, (P & 2 ? 1.0 : -1.0) * Gauss, (P & 4 ? 1.0 : -1.0) * Gauss};
        // Gradients (in x) of the eight shape functions and of the three incompatible modes.
        double Grad[8][3];
        for (int32 A = 0; A < 8; ++A)
        {
            const double S[3] = {A & 1 ? 1.0 : -1.0, A & 2 ? 1.0 : -1.0, A & 4 ? 1.0 : -1.0};
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                double Value = S[Axis] / 8.0;
                for (int32 Other = 0; Other < 3; ++Other)
                {
                    if (Other != Axis)
                    {
                        Value *= 1.0 + S[Other] * Xi[Other];
                    }
                }
                Grad[A][Axis] = Value * Scale;
            }
        }
        // Strain rows: xx, yy, zz, xy, yz, zx.
        auto Strain = [](FDense& B, int32 Column, int32 Component, const double G[3])
        {
            B(Component, Column) += G[Component];
            if (Component == 0) { B(3, Column) += G[1]; B(5, Column) += G[2]; }
            if (Component == 1) { B(3, Column) += G[0]; B(4, Column) += G[2]; }
            if (Component == 2) { B(4, Column) += G[1]; B(5, Column) += G[0]; }
        };
        FDense Bu = FDense::Zero(6, 24), Ba = FDense::Zero(6, 9);
        for (int32 A = 0; A < 8; ++A)
        {
            for (int32 C = 0; C < 3; ++C)
            {
                Strain(Bu, 3 * A + C, C, Grad[A]);
            }
        }
        for (int32 Mode = 0; Mode < 3; ++Mode)
        {
            double G[3] = {0.0, 0.0, 0.0};
            G[Mode] = -2.0 * Xi[Mode] * Scale; // d(1 - xi^2)/dx
            for (int32 C = 0; C < 3; ++C)
            {
                Strain(Ba, 3 * Mode + C, C, G);
            }
        }
        Kuu += Weight * Bu.transpose() * D * Bu;
        Kua += Weight * Bu.transpose() * D * Ba;
        Kaa += Weight * Ba.transpose() * D * Ba;
    }
    return Kuu - Kua * Kaa.ldlt().solve(Kua.transpose());
}
} // namespace McpModalFem
