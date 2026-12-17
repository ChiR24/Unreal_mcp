// Copyright (c) 2025 EngineWire Contributors
//
// The spin proof's invariant ellipse (McpVehicleEllipse.h).

#include "Vehicle/McpVehicleEllipse.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"
#include "McpPhysicsLatent.h"

namespace McpVehicle::Spin
{
using McpValidated::FInterval;

FInputs InputsOf(FSteerLaw SteerAt, double Lo, double Hi)
{
    FInputs Out;
    Out.Lo = Lo, Out.Hi = Hi;
    TArray<double> A, B;
    SteerAt(Lo, A);
    SteerAt(Hi, B);
    Out.AtLo = A, Out.AtHi = B;
    SteerAt(0.5 * (Lo + Hi), Out.AtMid);
    for (int32 I = 0; I < A.Num(); ++I)
    {
        Out.Slope.Add(Hi > Lo ? (B[I] - A[I]) / (Hi - Lo) : 0.0);
        Out.HullLo.Add(FMath::Min(A[I], B[I]));
        Out.HullHi.Add(FMath::Max(A[I], B[I]));
    }
    return Out;
}

/** Each wheel's steer as a model of the input model S (the box's middle at 0 offset). */
TArray<FTaylorModel> SteerModels(const FInputs& In, const FTaylorModel& S, bool bAffine)
{
    TArray<FTaylorModel> Out;
    const double Mid = 0.5 * (In.Lo + In.Hi);
    for (int32 I = 0; I < In.AtMid.Num(); ++I)
    {
        if (bAffine)
        {
            Out.Add((S - Mid) * In.Slope[I] + In.AtMid[I]);
        }
        else
        {
            FTaylorModel Hull = S.Like(0.5 * (In.HullLo[I] + In.HullHi[I]));
            Hull.Rem = Hull.Rem + FInterval(-0.5 * (In.HullHi[I] - In.HullLo[I]), 0.5 * (In.HullHi[I] - In.HullLo[I]));
            Out.Add(Hull);
        }
    }
    return Out;
}

namespace
{
/** The linearised motion about a steady turn, in scaled states: zdot = A z + b s. */
bool Linearise(const FVehicle& V, double U, const FSteady& Turn, const TArray<double>& Steer, const TArray<double>& Slope, double A[2][2], double Bs[2])
{
    TArray<FDual> Delta;
    for (int32 I = 0; I < Steer.Num(); ++I)
    {
        FDual D(Steer[I]);
        D.D[2] = Slope[I];
        Delta.Add(D);
    }
    FDual DLat, DYaw;
    Rates<FDual>(V, U, FDual::Param(Turn.Lat, 0), FDual::Param(Turn.Yaw, 1), Delta, DLat, DYaw);
    // scaled: zdot_i = f_i / S_i, z_j = x_j / S_j
    A[0][0] = DLat.D[0], A[0][1] = DLat.D[1] * SR / SV, A[1][0] = DYaw.D[0] * SV / SR, A[1][1] = DYaw.D[1];
    Bs[0] = DLat.D[2] / SV, Bs[1] = DYaw.D[2] / SR;
    return FMath::IsFinite(A[0][0] + A[0][1] + A[1][0] + A[1][1]);
}

/** P with A^T P + P A = -I (Lyapunov), false where A is not stable. */
bool Lyapunov(const double A[2][2], double P[3])
{
    TArray<double> Pv;
    if (!McpValidated::SolveLinear({{2.0 * A[0][0], 2.0 * A[1][0], 0.0}, {A[0][1], A[0][0] + A[1][1], A[1][0]}, {0.0, 2.0 * A[0][1], 2.0 * A[1][1]}},
                                   {-1.0, 0.0, -1.0}, Pv))
    {
        return false;
    }
    P[0] = Pv[0], P[1] = Pv[1], P[2] = Pv[2];
    return P[0] > 0.0 && P[0] * P[2] - P[1] * P[1] > 0.0;
}

/** Whether V = z^T P z decreases along zdot = A z: A^T P + P A negative definite. */
bool Decreases(const double A[2][2], const double P[3])
{
    const double Q00 = 2.0 * (A[0][0] * P[0] + A[1][0] * P[1]);
    const double Q01 = A[0][0] * P[1] + A[1][0] * P[2] + P[0] * A[0][1] + P[1] * A[1][1];
    const double Q11 = 2.0 * (A[0][1] * P[1] + A[1][1] * P[2]);
    return Q00 < 0.0 && Q00 * Q11 - Q01 * Q01 > 0.0;
}

struct FBoundary
{
    const FVehicle& V;
    double U;
    const FInputs& In;
    const FEllipse& E;
    double Root;  // sqrt(c)
    bool bAffine;
    int32 Patches = 0;
    int32 MaxPatches = 0;
    const McpPhysicsLatent::FDeadline& Deadline;

    /** dV/dt < 0 on the boundary for angles [A0, A1] and inputs [S0, S1]. */
    bool Inwards(double A0, double A1, double S0, double S1, int32 Depth)
    {
        if (++Patches > MaxPatches || Deadline.Passed())
        {
            return false;
        }
        const FTaylorModel Angle = FTaylorModel::Variable(3, 5, 0, 0.5 * (A0 + A1), 0.5 * (A1 - A0));
        const FTaylorModel S = FTaylorModel::Variable(3, 5, 1, 0.5 * (S0 + S1), 0.5 * (S1 - S0));
        const FTaylorModel Co = McpValidated::Cos(Angle) * Root, Si = McpValidated::Sin(Angle) * Root;
        const FTaylorModel D0 = Co * E.M[0][0] + Si * E.M[0][1], D1 = Co * E.M[1][0] + Si * E.M[1][1];
        const FTaylorModel Lat = (D0 + (S - E.Mid) * E.Grad[0] + E.Hat[0]) * SV;
        const FTaylorModel Yaw = (D1 + (S - E.Mid) * E.Grad[1] + E.Hat[1]) * SR;
        FTaylorModel DLat, DYaw;
        RatesModel(V, U, Lat, Yaw, SteerModels(In, S, bAffine), DLat, DYaw);
        const FTaylorModel Z0 = DLat / SV, Z1 = DYaw / SR;
        const FTaylorModel Rate = (D0 * E.P[0][0] + D1 * E.P[0][1]) * Z0 + (D0 * E.P[0][1] + D1 * E.P[1][1]) * Z1;
        if (Rate.Bound().Hi < 0.0)
        {
            return true;
        }
        if (Depth <= 0)
        {
            return false;
        }
        const double Am = 0.5 * (A0 + A1), Sm = 0.5 * (S0 + S1);
        // split the angle, the wider side in its own units
        if ((A1 - A0) / (2.0 * PI) >= (S1 - S0) / FMath::Max(1e-9, In.Hi - In.Lo) || S1 - S0 <= 0.0)
        {
            return Inwards(A0, Am, S0, S1, Depth - 1) && Inwards(Am, A1, S0, S1, Depth - 1);
        }
        return Inwards(A0, A1, S0, Sm, Depth - 1) && Inwards(A0, A1, Sm, S1, Depth - 1);
    }
};
} // namespace

/** The ellipse about the box's steady turns. Its centre follows the chord between the turns at the box's ends (where a
 *  wheel reaches its grip inside the box the family of turns has a kink, which the gradient at the middle misses), and
 *  its P is one Lyapunov matrix for the linearisations at the middle and both ends where one serves them all (a common
 *  quadratic Lyapunov function across the kink), else the middle's. */
bool EllipseAt(const FVehicle& V, double U, const FInputs& In, FEllipse& Out)
{
    Out.Mid = 0.5 * (In.Lo + In.Hi);
    const FSteady Turn = SteadyTurn(V, U, In.AtMid);
    if (!Turn.bFound)
    {
        return false;
    }
    double A[2][2], Bs[2];
    if (!Linearise(V, U, Turn, In.AtMid, In.Slope, A, Bs))
    {
        return false;
    }
    const double Det = A[0][0] * A[1][1] - A[0][1] * A[1][0];
    if (FMath::Abs(Det) < 1e-12)
    {
        return false;
    }
    Out.Hat[0] = Turn.Lat / SV, Out.Hat[1] = Turn.Yaw / SR;
    Out.Rate = FMath::Abs(A[0][0] + A[1][1]);
    Out.Grad[0] = -(A[1][1] * Bs[0] - A[0][1] * Bs[1]) / Det;
    Out.Grad[1] = -(-A[1][0] * Bs[0] + A[0][0] * Bs[1]) / Det;
    double P[3];
    if (!Lyapunov(A, P))
    {
        return false; // the turn at the middle is not stable
    }
    // the linearisations P must serve: at the middle and both ends, and wherever a turn holds a wheel near its grip
    // edge, the same turn with that wheel on its other branch (an ellipse about the turn reaches across the edge)
    TArray<TArray<double>> Linear;
    auto AddAt = [&](const FSteady& At, const TArray<double>& Steer) {
        double Ai[2][2], Bi[2];
        if (Linearise(V, U, At, Steer, In.Slope, Ai, Bi))
        {
            Linear.Add({Ai[0][0], Ai[0][1], Ai[1][0], Ai[1][1]});
        }
        for (int32 I = 0; I < At.GripUse.Num(); ++I)
        {
            if (FMath::Abs(At.GripUse[I] - 1.0) < 0.1)
            {
                FVehicle Flipped = V;
                Flipped.Wheels[I].Friction *= At.GripUse[I] * (At.GripUse[I] > 1.0 ? 1.02 : 0.98);
                if (Linearise(Flipped, U, At, Steer, In.Slope, Ai, Bi))
                {
                    Linear.Add({Ai[0][0], Ai[0][1], Ai[1][0], Ai[1][1]});
                }
            }
        }
    };
    AddAt(Turn, In.AtMid);
    if (In.Hi > In.Lo)
    {
        const FSteady AtLo = SteadyTurn(V, U, In.AtLo, &Turn), AtHi = SteadyTurn(V, U, In.AtHi, &Turn);
        if (AtLo.bFound && AtHi.bFound)
        {
            Out.Grad[0] = (AtHi.Lat - AtLo.Lat) / SV / (In.Hi - In.Lo);
            Out.Grad[1] = (AtHi.Yaw - AtLo.Yaw) / SR / (In.Hi - In.Lo);
            AddAt(AtLo, In.AtLo);
            AddAt(AtHi, In.AtHi);
        }
    }
    // one P for them all where one serves: each one's Lyapunov P scaled to unit trace, summed
    if (Linear.Num() > 1)
    {
        double Common[3] = {0.0, 0.0, 0.0};
        bool bStable = true;
        for (const TArray<double>& Each : Linear)
        {
            const double Ai[2][2] = {{Each[0], Each[1]}, {Each[2], Each[3]}};
            double Pi[3];
            bStable = bStable && Lyapunov(Ai, Pi);
            for (int32 K = 0; bStable && K < 3; ++K)
            {
                Common[K] += Pi[K] / (Pi[0] + Pi[2]);
            }
        }
        for (const TArray<double>& Each : Linear)
        {
            const double Ai[2][2] = {{Each[0], Each[1]}, {Each[2], Each[3]}};
            bStable = bStable && Decreases(Ai, Common);
        }
        if (bStable)
        {
            P[0] = Common[0], P[1] = Common[1], P[2] = Common[2];
        }
    }
    Out.P[0][0] = P[0], Out.P[0][1] = Out.P[1][0] = P[1], Out.P[1][1] = P[2];
    const double DetP = P[0] * P[2] - P[1] * P[1];
    const double L11 = FMath::Sqrt(P[0]), L21 = P[1] / L11, L22 = FMath::Sqrt(P[2] - L21 * L21);
    Out.M[0][0] = 1.0 / L11, Out.M[0][1] = -L21 / (L11 * L22), Out.M[1][0] = 0.0, Out.M[1][1] = 1.0 / L22;
    Out.PinvVV = P[2] / DetP;
    return true;
}

/** V of the states (v, r) as models, the input as a model. */
FTaylorModel Level(const FEllipse& E, const FTaylorModel& Lat, const FTaylorModel& Yaw, const FTaylorModel& S)
{
    const FTaylorModel D0 = Lat / SV - ((S - E.Mid) * E.Grad[0] + E.Hat[0]);
    const FTaylorModel D1 = Yaw / SR - ((S - E.Mid) * E.Grad[1] + E.Hat[1]);
    return D0 * D0 * E.P[0][0] + D0 * D1 * (2.0 * E.P[0][1]) + D1 * D1 * E.P[1][1];
}

bool Inwards(const FVehicle& V, double U, const FInputs& In, const FEllipse& E, double Root, bool bAffine, int32 MaxPatches, const McpPhysicsLatent::FDeadline& Deadline)
{
    FBoundary Boundary{V, U, In, E, Root, bAffine, 0, MaxPatches, Deadline};
    return Boundary.Inwards(0.0, 2.0 * PI, In.Lo, In.Hi, 16);
}

/** Where the steady turn of a held input keeps a wheel at its grip edge (within 3%), the sideslip there is restored by
 *  nothing past it (a clipped wheel's force does not grow), so no ellipse about it is inward: said, for the why. */
FString EdgeOf(const FVehicle& V, double U, const TArray<double>& Delta)
{
    const FSteady Turn = SteadyTurn(V, U, Delta);
    FString Wheels;
    for (int32 I = 0; Turn.bFound && I < Turn.GripUse.Num(); ++I)
    {
        if (FMath::Abs(Turn.GripUse[I] - 1.0) < 0.03)
        {
            Wheels += FString::Printf(TEXT("%s%d (%s)"), Wheels.IsEmpty() ? TEXT("") : TEXT(", "), I, V.Wheels[I].Axle == 0 ? TEXT("front") : TEXT("rear"));
        }
    }
    return Wheels.IsEmpty() ? FString() : FString::Printf(TEXT("; its steady turn holds wheels %s at their grip edge, where a clipped tyre's force no longer restores the sideslip"), *Wheels);
}
} // namespace McpVehicle::Spin
