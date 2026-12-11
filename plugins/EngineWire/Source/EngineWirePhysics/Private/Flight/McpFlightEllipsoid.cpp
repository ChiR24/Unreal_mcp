// Copyright (c) 2025 EngineWire Contributors
//
// The gust proof's Lyapunov function (McpFlightEllipsoid.h): the exact angle-of-attack bounds of an ellipsoid, and the
// search over the Lyapunov equation's weights that makes it tightest.

#include "Flight/McpFlightEllipsoid.h"

#include "Flight/McpFlightMatrix.h"

namespace McpFlight
{
namespace Ellipsoid
{
using namespace Matrix4;


// Over x^T P x <= c the largest of the linear functional w - t u is (W - t U) + sqrt(c a^T P^-1 a), so tan(alpha) <= t
// holds where that is at most 0; t is found by bisection, and the same for -w / u.
bool TanBounds(const FEllipsoid& E, double Level, const TState<double>& At, double& OutHi, double& OutLo)
{
    const auto& Pi = E.Pi;
    const double Du = StateScale[0] * FMath::Sqrt(Level * Pi[0][0]);
    if (At.U - Du <= 0.0)
    {
        return false;
    }
    auto Extent = [&](double T, double Sign) {
        const double A0 = -T * StateScale[0], A1 = Sign * StateScale[1];
        return FMath::Sqrt(Level * FMath::Max(0.0, A0 * A0 * Pi[0][0] + 2.0 * A0 * A1 * Pi[0][1] + A1 * A1 * Pi[1][1]));
    };
    for (const double Sign : {1.0, -1.0})
    {
        double Lo = -1e3, Hi = 1e3;
        for (int32 Step = 0; Step < 200; ++Step)
        {
            const double T = 0.5 * (Lo + Hi);
            (Sign * At.W - T * At.U + Extent(T, Sign) <= 0.0 ? Hi : Lo) = T;
        }
        (Sign > 0.0 ? OutHi : OutLo) = Sign * Hi;
    }
    return true;
}


double Holding(const FEllipsoid& E, const double Dir[4], double Gust)
{
    double Sum = 0.0;
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            Sum += Dir[I] * E.P[I][J] * Dir[J];
        }
    }
    return Sum * Gust * Gust;
}

bool Shape(const double A[4][4], const double Dir[4], double Gust, double Margin, const TState<double>& At, FField Field, FEllipsoid& Out)
{
    // the surface's sample directions: every vector of entries -1, -1/2, 0, 1/2 and 1 but 0
    TArray<TArray<double>> Samples;
    for (int32 Code = 1; Code < 625; ++Code)
    {
        if (Code == 312)
        {
            continue; // the zero vector
        }
        TArray<double>& S = Samples.AddDefaulted_GetRef();
        for (int32 K = 0, C = Code; K < 4; ++K, C /= 5)
        {
            S.Add(0.5 * double(C % 5) - 1.0);
        }
    }
    auto Sampled = [&](const FEllipsoid& E, double Level) {
        double Worst = -HUGE_VAL;
        for (const TArray<double>& S : Samples)
        {
            const double Norm = FMath::Sqrt(S[0] * S[0] + S[1] * S[1] + S[2] * S[2] + S[3] * S[3]);
            double X[4], F[4], Vdot = 0.0;
            for (int32 I = 0; I < 4; ++I)
            {
                X[I] = 0.0;
                for (int32 J = 0; J < 4; ++J)
                {
                    X[I] += E.LinvT[I][J] * S[J] * FMath::Sqrt(Level) / Norm;
                }
            }
            Field(X, F);
            for (int32 I = 0; I < 4; ++I)
            {
                for (int32 J = 0; J < 4; ++J)
                {
                    Vdot += 2.0 * X[I] * E.P[I][J] * F[J];
                }
            }
            Worst = FMath::Max(Worst, Vdot / Level);
        }
        return Worst;
    };
    auto Cost = [&](const double Logs[3], FEllipsoid& E) {
        const double Q[4] = {FMath::Pow(10.0, Logs[0]), 1.0, FMath::Pow(10.0, Logs[1]), FMath::Pow(10.0, Logs[2])};
        double Hi = 0.0, Lo = 0.0, Lt[4][4];
        if (!Lyapunov(A, Q, E.P) || !Cholesky(E.P, E.L) || !Inverse(E.P, E.Pi))
        {
            return HUGE_VAL;
        }
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 J = 0; J < 4; ++J)
            {
                Lt[I][J] = E.L[J][I];
            }
        }
        if (!Inverse(Lt, E.LinvT) || !TanBounds(E, Holding(E, Dir, Gust), At, Hi, Lo))
        {
            return HUGE_VAL;
        }
        // a shape whose V falls slower than Margin, in the linear motion or in the full model sampled on its surface,
        // leaves the proof no room (Topcu, Packard and Seiler, "Local stability analysis using simulations and
        // sum-of-squares programming", Automatica 2008, shape a certificate by samples before proving it): a penalty
        // pushes back toward it
        E.Rate = FMath::Max(LargestRate(A, E.P, E.L), Sampled(E, Holding(E, Dir, Gust)));
        return FMath::Max(Hi, -Lo) + (E.Rate > -Margin ? 1.0 + (E.Rate + Margin) / Margin : 0.0);
    };
    double Logs[3] = {0.0, 0.0, 0.0};
    double Best = Cost(Logs, Out);
    for (double Step = 2.0; Step > 0.02;)
    {
        bool bMoved = false;
        for (int32 K = 0; K < 3; ++K)
        {
            for (const double Sign : {1.0, -1.0})
            {
                double Try[3] = {Logs[0], Logs[1], Logs[2]};
                Try[K] = FMath::Clamp(Try[K] + Sign * Step, -8.0, 8.0);
                FEllipsoid E;
                const double Got = Cost(Try, E);
                if (Got < Best)
                {
                    Best = Got;
                    Out = E;
                    FMemory::Memcpy(Logs, Try, sizeof(Logs));
                    bMoved = true;
                }
            }
        }
        Step = bMoved ? Step : Step * 0.5;
    }
    return Best < HUGE_VAL;
}
} // namespace Ellipsoid
} // namespace McpFlight
