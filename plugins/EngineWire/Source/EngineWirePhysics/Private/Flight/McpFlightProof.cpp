// Copyright (c) 2025 EngineWire Contributors
//
// The gust proof (McpFlightProof.h), by invariance. A sharp-edged vertical gust g (earth axes, up positive) strikes
// the aircraft at trim. A steady, uniform wind leaves the equations of motion relative to the air as they are, so the
// gust is the jump it makes in the air-relative state, g (-sin theta, cos theta) in (u, w), and the motion after it is
// the gust-free motion from there. With x the scaled states (McpFlightEllipsoid.h) and V(x) = x^T P x from the
// Lyapunov equation of the linearization, if dV/dt = 2 x^T P f(x) < 0 at every point of the ellipsoid V = c, no motion
// that starts inside can leave it (Khalil, Nonlinear Systems, 4.8), and c is chosen so that every jump |g| <= G starts
// inside. The ellipsoid then bounds the angle of attack for all time. dV/dt is the full nonlinear model on Taylor
// models over patches of the ellipsoid's surface (the faces of a cube, each point s sent to sqrt(c) L^-T s / |s|),
// bounded rigorously; a patch whose bound does not settle the sign is halved (branch and bound). The level grows from
// the smallest that holds every jump until a certificate holds or the bound reaches the stall. Beside it the worst
// gusts are flown in double (fourth-order Runge-Kutta): a real excursion past the stall is reported with its time.

#include "Flight/McpFlightProof.h"

#include "Flight/McpFlightEllipsoid.h"
#include "Foundation/Solvers/Validated/McpTaylorModel.h"
#include "McpPhysicsLatent.h"

#include "Async/ParallelFor.h"

#include <atomic>

namespace McpFlight
{
namespace
{
using McpValidated::FInterval;
using McpValidated::FTaylorModel;
using Ellipsoid::StateScale;

TState<double> Struck(const FTrim& T, double Gust)
{
    TState<double> S = TrimState(T);
    S.U -= Gust * FMath::Sin(S.Theta);
    S.W += Gust * FMath::Cos(S.Theta);
    return S;
}

double FlyWorst(const FAircraft& A, const FTrim& T, double Gust, double Seconds, double& OutAt)
{
    FControls C;
    C.Elevator = T.Elevator;
    C.Throttle = T.Throttle;
    const TTuned<double> Tuned = TunedOf(A);
    auto Rate = [&](const TState<double>& S) { return Derivatives(A, Tuned, S, C); };
    auto Step = [](const TState<double>& F, const TState<double>& D, double K) {
        return TState<double>{F.U + D.U * K, F.V + D.V * K, F.W + D.W * K, F.P + D.P * K, F.Q + D.Q * K, F.R + D.R * K, F.Phi + D.Phi * K, F.Theta + D.Theta * K};
    };
    TState<double> S = Struck(T, Gust);
    const double H = 0.005;
    double Worst = -HUGE_VAL;
    for (double Time = 0.0; Time < Seconds; Time += H)
    {
        const double Tan = FMath::Abs(S.W / S.U);
        if (Tan > Worst)
        {
            Worst = Tan;
            OutAt = Time;
        }
        const TState<double> K1 = Rate(S), K2 = Rate(Step(S, K1, H / 2)), K3 = Rate(Step(S, K2, H / 2)), K4 = Rate(Step(S, K3, H));
        S = Step(Step(Step(Step(S, K1, H / 6), K2, H / 3), K3, H / 3), K4, H / 6);
    }
    return Worst;
}

/** The scaled linearization A at trim (dual numbers over u, w, q, theta). */
void Linear(const FAircraft& Ac, const FTrim& T, double A[4][4])
{
    const TState<double> At = TrimState(T);
    TState<FDual> S = {At.U, At.V, At.W, At.P, At.Q, At.R, At.Phi, At.Theta};
    S.U = FDual::Param(At.U, 0), S.W = FDual::Param(At.W, 1), S.Q = FDual::Param(At.Q, 2), S.Theta = FDual::Param(At.Theta, 3);
    FControls C;
    C.Elevator = T.Elevator;
    C.Throttle = T.Throttle;
    const TState<FDual> D = Derivatives(Ac, TunedOf(Ac), S, C);
    const FDual* const Rows[4] = {&D.U, &D.W, &D.Q, &D.Theta};
    for (int32 I = 0; I < 4; ++I)
    {
        for (int32 J = 0; J < 4; ++J)
        {
            A[I][J] = Rows[I]->D[J] * StateScale[J] / StateScale[I];
        }
    }
}

/** dV/dt < 0 on every point of the surface V = Level, by branch and bound over the cube faces' patches. */
struct FSurface
{
    const FAircraft& Ac;
    const FTrim& T;
    const Ellipsoid::FEllipsoid& E;
    const FGustBox& Box;
    double Level;
    TState<double> At;
    std::atomic<int32> Patches{0};
    std::atomic<bool> bFailed{false};
    std::atomic<bool> bOutOfTime{false};

    bool Patch(int32 Face, const double Lo[3], const double Hi[3], int32 Depth, int32& Count)
    {
        if (bFailed.load(std::memory_order_relaxed))
        {
            return false; // another face already failed this level, or the budget ran out
        }
        if (Box.Deadline && Box.Deadline->Passed())
        {
            bOutOfTime = true;
            return false;
        }
        ++Count;
        constexpr int32 Nv = 3, Order = 3;
        const FTaylorModel One = FTaylorModel::Constant(Nv, Order, Face < 4 ? 1.0 : -1.0), Zero = One * 0.0;
        FTaylorModel Sv[4] = {One, One, One, One};
        for (int32 K = 0, F = 0; K < 4; ++K)
        {
            if (K != Face % 4)
            {
                Sv[K] = FTaylorModel::Variable(Nv, Order, F, 0.5 * (Lo[F] + Hi[F]), 0.5 * (Hi[F] - Lo[F]));
                ++F;
            }
        }
        const FTaylorModel Norm = McpValidated::Inverse(McpValidated::Sqrt(Sv[0] * Sv[0] + Sv[1] * Sv[1] + Sv[2] * Sv[2] + Sv[3] * Sv[3])) * FMath::Sqrt(Level);
        FTaylorModel X[4] = {Zero, Zero, Zero, Zero};
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 J = 0; J < 4; ++J)
            {
                X[I] = X[I] + Sv[J] * E.LinvT[I][J];
            }
            X[I] = X[I] * Norm;
        }
        const TState<FTaylorModel> S = {X[0] * StateScale[0] + At.U, Zero, X[1] * StateScale[1] + At.W, Zero, X[2] * StateScale[2] + At.Q, Zero, Zero, X[3] * StateScale[3] + At.Theta};
        FControls C;
        C.Elevator = T.Elevator;
        C.Throttle = T.Throttle;
        const TState<FTaylorModel> D = Derivatives(Ac, TunedOf(Ac), S, C);
        const FTaylorModel Fs[4] = {D.U / StateScale[0], D.W / StateScale[1], D.Q / StateScale[2], D.Theta / StateScale[3]};
        FTaylorModel Vdot = Zero;
        for (int32 I = 0; I < 4; ++I)
        {
            for (int32 J = 0; J < 4; ++J)
            {
                Vdot = Vdot + X[I] * Fs[J] * (2.0 * E.P[I][J]);
            }
        }
        const FInterval Bound = Vdot.Bound();
        if (Bound.IsFinite() && Bound.Hi < 0.0)
        {
            return true;
        }
        if ((Bound.IsFinite() && Vdot.ConstantTerm() >= 0.0) || Depth >= Box.MaxDepth || Count > Box.MaxPatches / 8)
        {
            return false; // the patch's centre points outward (no certificate at this level), or the split is spent
        }
        int32 Wide = 0;
        for (int32 K = 1; K < 3; ++K)
        {
            Wide = Hi[K] - Lo[K] > Hi[Wide] - Lo[Wide] ? K : Wide;
        }
        const double Mid = 0.5 * (Lo[Wide] + Hi[Wide]);
        double Lo2[3] = {Lo[0], Lo[1], Lo[2]}, Hi1[3] = {Hi[0], Hi[1], Hi[2]};
        Hi1[Wide] = Mid;
        Lo2[Wide] = Mid;
        return Patch(Face, Lo, Hi1, Depth + 1, Count) && Patch(Face, Lo2, Hi, Depth + 1, Count);
    }

    /** The eight faces in parallel; the first to fail stops the rest. */
    bool Holds()
    {
        bFailed = false;
        Patches = 0;
        ParallelFor(8, [this](int32 Face) {
            const double Lo[3] = {-1.0, -1.0, -1.0}, Hi[3] = {1.0, 1.0, 1.0};
            int32 Count = 0;
            if (!Patch(Face, Lo, Hi, 0, Count))
            {
                bFailed = true;
            }
            Patches += Count;
        });
        return !bFailed;
    }
};

/** The proof itself; ProveGust times it. */
FGustProof ProveGustWithin(const FAircraft& Ac, const FTrim& T, const FGustBox& Box)
{
    FGustProof Out;
    const double Limit = FMath::Tan(Ac.StallAlpha);
    for (const double Gust : {Box.GustCms, -Box.GustCms})
    {
        double When = 0.0;
        const double Tan = FlyWorst(Ac, T, Gust, Box.Seconds, When);
        if (Tan > Out.SampledTan)
        {
            Out.SampledTan = Tan;
            Out.SampledAt = When;
        }
    }
    if (Out.SampledTan >= Limit)
    {
        Out.Verdict = FGustProof::EVerdict::Violated;
        return Out;
    }
    double A[4][4];
    Linear(Ac, T, A);
    const TState<double> At = TrimState(T);
    const double Dir[4] = {-FMath::Sin(At.Theta) / StateScale[0], FMath::Cos(At.Theta) / StateScale[1], 0.0, 0.0}; // a unit gust's jump
    FControls C;
    C.Elevator = T.Elevator;
    C.Throttle = T.Throttle;
    const TTuned<double> Tuned = TunedOf(Ac);
    auto Field = [&](const double* X, double* OutRate) {
        const TState<double> S = {X[0] * StateScale[0] + At.U, 0.0, X[1] * StateScale[1] + At.W, 0.0, X[2] * StateScale[2] + At.Q, 0.0, 0.0, X[3] * StateScale[3] + At.Theta};
        const TState<double> D = Derivatives(Ac, Tuned, S, C);
        const double Rates[4] = {D.U, D.W, D.Q, D.Theta};
        for (int32 I = 0; I < 4; ++I)
        {
            OutRate[I] = Rates[I] / StateScale[I];
        }
    };
    // a shape held to a faster decay is rounder and leaves the nonlinear terms more room, but bounds the angle of
    // attack more loosely: the margins are tried from the tightest bound up, and the first certificate stands
    for (const double Margin : {0.5 * Box.Margin, Box.Margin, 2.0 * Box.Margin, 4.0 * Box.Margin})
    {
        Ellipsoid::FEllipsoid E;
        if (!Ellipsoid::Shape(A, Dir, Box.GustCms, Margin, At, Field, E))
        {
            Out.Why = TEXT("the longitudinal motion at trim is not stable, so no ellipsoid holds it");
            return Out;
        }
        FSurface Surface{Ac, T, E, Box, 1.0001 * Ellipsoid::Holding(E, Dir, Box.GustCms) + 1e-12, At};
        for (int32 Round = 0; Round < 24; ++Round, Surface.Level *= 1.25)
        {
            double AlphaHi = 0.0, AlphaLo = 0.0;
            if (!Ellipsoid::TanBounds(E, Surface.Level, At, AlphaHi, AlphaLo) || AlphaHi >= Limit || -AlphaLo >= Limit)
            {
                Out.Why = FString::Printf(TEXT("no invariant ellipsoid below the stall: by the level %.3g the angle of attack could reach %.1f degrees"),
                                          Surface.Level, FMath::RadiansToDegrees(FMath::Atan(FMath::Max(AlphaHi, -AlphaLo))));
                break;
            }
            const bool bHolds = Surface.Holds();
            Out.Patches += Surface.Patches;
            if (Surface.bOutOfTime)
            {
                Out.bOutOfTime = true;
                Out.Why = FString::Printf(TEXT("the proof's %.0f s budget (proofSeconds) ran out after %d surface patches, before a level settled"), Box.Deadline->End - Box.Deadline->Start, Out.Patches);
                return Out;
            }
            if (bHolds)
            {
                Out.Verdict = FGustProof::EVerdict::Proved;
                Out.Level = Surface.Level;
                Out.Margin = Margin;
                Out.AlphaHiDeg = FMath::RadiansToDegrees(FMath::Atan(AlphaHi));
                Out.AlphaLoDeg = FMath::RadiansToDegrees(FMath::Atan(AlphaLo));
                Out.SpeedBandCms = StateScale[0] * FMath::Sqrt(Surface.Level * E.Pi[0][0]);
                Out.Why.Reset();
                return Out;
            }
        }
    }
    if (Out.Why.IsEmpty())
    {
        Out.Why = TEXT("no level settled the sign of dV/dt on every patch at the finest split");
    }
    return Out;
}
} // namespace

FGustProof ProveGust(const FAircraft& Ac, const FTrim& T, const FGustBox& Box)
{
    const double Started = FPlatformTime::Seconds();
    FGustProof Out = ProveGustWithin(Ac, T, Box);
    Out.Seconds = FPlatformTime::Seconds() - Started;
    return Out;
}
} // namespace McpFlight
