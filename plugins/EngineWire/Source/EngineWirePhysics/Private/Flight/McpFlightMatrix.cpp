// Copyright (c) 2025 EngineWire Contributors
//
// 4 x 4 matrix work for the gust proof (McpFlightMatrix.h): the Lyapunov equation as one linear system, Cholesky,
// the inverse, and the decay rate as the largest eigenvalue of L^-1 (A^T P + P A) L^-T (cyclic Jacobi).

#include "Flight/McpFlightMatrix.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"

namespace McpFlight
{
namespace Matrix4
{
bool Cholesky(const double P[4][4], double L[4][4])
{
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            L[I][J] = 0.0;
        }
    }
    for (int32 J = 0; J < 4; ++J)
    {
        double D = P[J][J];
        for (int32 K = 0; K < J; ++K)
        {
            D -= L[J][K] * L[J][K];
        }
        if (D <= 0.0)
        {
            return false;
        }
        L[J][J] = FMath::Sqrt(D);
        for (int32 I = J + 1; I < 4; ++I)
        {
            double S = P[I][J];
            for (int32 K = 0; K < J; ++K)
            {
                S -= L[I][K] * L[J][K];
            }
            L[I][J] = S / L[J][J];
        }
    }
    return true;
}
bool Lyapunov(const double A[4][4], const double Q[4], double P[4][4])
{
    TArray<TArray<double>> M;
    TArray<double> B, X;
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            TArray<double>& Row = M.AddDefaulted_GetRef();
            Row.SetNumZeroed(16);
            for (int32 K = 0; K < 4; ++K)
            {
                Row[K * 4 + J] += A[K][I]; // (A^T P)_ij = sum_k A_ki P_kj
                Row[I * 4 + K] += A[K][J]; // (P A)_ij = sum_k P_ik A_kj
            }
            B.Add(I == J ? -Q[I] : 0.0);
        }
    }
    if (!McpValidated::SolveLinear(M, B, X))
    {
        return false;
    }
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            P[I][J] = 0.5 * (X[I * 4 + J] + X[J * 4 + I]);
        }
    }
    return true;
}

bool Inverse(const double P[4][4], double Out[4][4])
{
    TArray<TArray<double>> Rows;
    for (int32 I = 0; I < 4; ++I)
    {
        Rows.Add({P[I][0], P[I][1], P[I][2], P[I][3]});
    }
    for (int32 Col = 0; Col < 4; ++Col)
    {
        TArray<double> Unit = {0.0, 0.0, 0.0, 0.0}, X;
        Unit[Col] = 1.0;
        if (!McpValidated::SolveLinear(Rows, Unit, X))
        {
            return false;
        }
        for (int32 Row = 0; Row < 4; ++Row)
        {
            Out[Row][Col] = X[Row];
        }
    }
    return true;
}

double LargestEigen(double M[4][4])
{
    for (int32 Sweep = 0; Sweep < 50; ++Sweep)
    {
        double Off = 0.0;
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 J = I + 1; J < 4; ++J)
            {
                Off += M[I][J] * M[I][J];
            }
        }
        if (Off < 1e-30)
        {
            break;
        }
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 J = I + 1; J < 4; ++J)
            {
                if (FMath::Abs(M[I][J]) < 1e-300)
                {
                    continue;
                }
                const double Theta = 0.5 * (M[J][J] - M[I][I]) / M[I][J];
                const double T = (Theta >= 0.0 ? 1.0 : -1.0) / (FMath::Abs(Theta) + FMath::Sqrt(Theta * Theta + 1.0));
                const double C = 1.0 / FMath::Sqrt(T * T + 1.0), S = T * C;
                for (int32 K = 0; K < 4; ++K)
                {
                    const double Ki = M[K][I], Kj = M[K][J];
                    M[K][I] = C * Ki - S * Kj;
                    M[K][J] = S * Ki + C * Kj;
                }
                for (int32 K = 0; K < 4; ++K)
                {
                    const double Ik = M[I][K], Jk = M[J][K];
                    M[I][K] = C * Ik - S * Jk;
                    M[J][K] = S * Ik + C * Jk;
                }
            }
        }
    }
    return FMath::Max(FMath::Max(M[0][0], M[1][1]), FMath::Max(M[2][2], M[3][3]));
}

double LargestRate(const double Av[4][4], const double P[4][4], const double L[4][4])
{
    double M[4][4], Y[4][4], N[4][4];
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            double Sum = 0.0;
            for (int32 K = 0; K < 4; ++K)
            {
                Sum += Av[K][I] * P[K][J] + P[I][K] * Av[K][J];
            }
            M[I][J] = Sum;
        }
    }
    // Y = L^-1 M, then N = Y L^-T = (L^-1 Y^T)^T, both by forward substitution
    auto Forward = [&L](const double In[4][4], double Res[4][4]) {
        for (int32 Col = 0; Col < 4; ++Col)
        {
            for (int32 I = 0; I < 4; ++I)
            {
                double Sum = In[I][Col];
                for (int32 K = 0; K < I; ++K)
                {
                    Sum -= L[I][K] * Res[K][Col];
                }
                Res[I][Col] = Sum / L[I][I];
            }
        }
    };
    Forward(M, Y);
    double Yt[4][4];
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            Yt[I][J] = Y[J][I];
        }
    }
    Forward(Yt, N);
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = I + 1; J < 4; ++J)
        {
            N[I][J] = N[J][I] = 0.5 * (N[I][J] + N[J][I]);
        }
    }
    return LargestEigen(N);
}

} // namespace Matrix4
} // namespace McpFlight
