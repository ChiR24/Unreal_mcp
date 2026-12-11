// Copyright (c) 2025 EngineWire Contributors
//
// Kepler orbits (McpOrbit.h): the perifocal axes, the state at a time, the elements of a state, and Lambert's problem.

#include "Orbits/McpOrbit.h"

namespace McpOrbit
{
namespace
{
using namespace McpValidated;

constexpr double TwoPi = 2.0 * McpValidated::Pi;

double Wrap(double Angle)
{
    Angle = FMath::Fmod(Angle, TwoPi);
    return Angle < 0.0 ? Angle + TwoPi : Angle;
}

FDual Cosh(const FDual& X) { return 0.5 * (Exp(X) + Exp(-X)); }
FDual Sinh(const FDual& X) { return 0.5 * (Exp(X) - Exp(-X)); }

/** Stumpff's S(z) and C(z), by their series near 0 where the closed forms cancel. */
void Stumpff(const FDual& Z, FDual& S, FDual& C)
{
    if (FMath::Abs(Z.V) < 1e-3)
    {
        S = 1.0 / 6.0 - Z / 120.0 + Z * Z / 5040.0 - Z * Z * Z / 362880.0;
        C = 0.5 - Z / 24.0 + Z * Z / 720.0 - Z * Z * Z / 40320.0;
        return;
    }
    if (Z.V > 0.0)
    {
        const FDual R = Sqrt(Z);
        S = (R - Sin(R)) / (R * R * R);
        C = (1.0 - Cos(R)) / Z;
        return;
    }
    const FDual R = Sqrt(-Z);
    S = (Sinh(R) - R) / (R * R * R);
    C = (Cosh(R) - 1.0) / (-Z);
}

struct FLambertTerms
{
    FDual Y;
    FDual F;
};

/** y(z) and F(z) = (y/C)^(3/2) S + A sqrt(y) - sqrt(mu) dt, the universal-variable time equation. */
FLambertTerms Terms(const FDual& Z, double R1, double R2, double A, double Mu, double Dt)
{
    FDual S, C;
    Stumpff(Z, S, C);
    FLambertTerms Out;
    Out.Y = R1 + R2 + A * (Z * S - 1.0) / Sqrt(C);
    const FDual Ratio = Out.Y / C;
    Out.F = Ratio * Sqrt(Ratio) * S + A * Sqrt(Out.Y) - FMath::Sqrt(Mu) * Dt;
    return Out;
}
} // namespace

void Axes(const FElements& El, TV3<double>& P, TV3<double>& Q)
{
    const double CO = FMath::Cos(El.Raan), SO = FMath::Sin(El.Raan);
    const double CW = FMath::Cos(El.ArgP), SW = FMath::Sin(El.ArgP);
    const double CI = FMath::Cos(El.I), SI = FMath::Sin(El.I);
    P = {CO * CW - SO * SW * CI, SO * CW + CO * SW * CI, SW * SI};
    Q = {-CO * SW - SO * CW * CI, -SO * SW + CO * CW * CI, CW * SI};
}

void StateAt(const FElements& El, double Mu, double Time, TV3<double>& Pos, TV3<double>& Vel)
{
    const double N = MeanMotion(El.A, Mu);
    const double E = EccentricAnomaly<double>(El.M0 + N * Time, El.E);
    const double B = El.A * FMath::Sqrt(1.0 - El.E * El.E);
    const double Denominator = 1.0 - El.E * FMath::Cos(E);
    TV3<double> P, Q;
    Axes(El, P, Q);
    Pos = Scale(P, El.A * (FMath::Cos(E) - El.E)) + Scale(Q, B * FMath::Sin(E));
    Vel = Scale(P, -El.A * N * FMath::Sin(E) / Denominator) + Scale(Q, B * N * FMath::Cos(E) / Denominator);
}

bool ElementsFromState(const TV3<double>& Pos, const TV3<double>& Vel, double Mu, double Time, FElements& Out)
{
    const double R = Norm(Pos);
    const double V2 = Dot(Vel, Vel);
    const TV3<double> H = Cross(Pos, Vel);
    const double HN = Norm(H);
    const double Energy = 0.5 * V2 - Mu / R;
    if (R <= 0.0 || HN <= 1e-12 * R * FMath::Sqrt(V2) || Energy >= 0.0)
    {
        return false;
    }
    const TV3<double> EVec = Scale(Scale(Pos, V2 - Mu / R) - Scale(Vel, Dot(Pos, Vel)), 1.0 / Mu);
    Out.E = Norm(EVec);
    if (Out.E >= 1.0)
    {
        return false;
    }
    Out.A = -Mu / (2.0 * Energy);
    const TV3<double> HHat = Scale(H, 1.0 / HN);
    Out.I = FMath::Atan2(FMath::Sqrt(H.X * H.X + H.Y * H.Y), H.Z);
    // the node, or +X for an orbit in the reference plane; W lies 90 degrees ahead of it in the orbit's plane
    const TV3<double> NodeRaw = {-H.Y, H.X, 0.0};
    const double NodeLen = Norm(NodeRaw);
    const TV3<double> Node = NodeLen > 1e-12 * HN ? Scale(NodeRaw, 1.0 / NodeLen) : TV3<double>{FMath::Cos(0.0), 0.0, 0.0};
    Out.Raan = NodeLen > 1e-12 * HN ? Wrap(FMath::Atan2(Node.Y, Node.X)) : 0.0;
    if (NodeLen <= 1e-12 * HN && H.Z < 0.0)
    {
        Out.Raan = McpValidated::Pi; // retrograde equatorial: node +X with the orbit turned over
    }
    TV3<double> NodeDir, P, Q;
    {
        FElements Plane;
        Plane.I = Out.I;
        Plane.Raan = Out.Raan;
        Axes(Plane, NodeDir, Q);
    }
    const TV3<double> W = Cross(HHat, NodeDir);
    Out.ArgP = Out.E > 1e-10 ? Wrap(FMath::Atan2(Dot(EVec, W), Dot(EVec, NodeDir))) : 0.0;
    Axes(Out, P, Q);
    const double Nu = FMath::Atan2(Dot(Pos, Q), Dot(Pos, P));
    const double E = FMath::Atan2(FMath::Sqrt(1.0 - Out.E * Out.E) * FMath::Sin(Nu), Out.E + FMath::Cos(Nu));
    Out.M0 = Wrap(E - Out.E * FMath::Sin(E) - MeanMotion(Out.A, Mu) * Time);
    return true;
}

bool Lambert(const TV3<double>& R1, const TV3<double>& R2, double TimeOfFlight, double Mu, bool bLongWay, TV3<double>& OutV1,
             TV3<double>& OutV2, int32& OutIterations)
{
    const double N1 = Norm(R1), N2 = Norm(R2);
    OutIterations = 0;
    if (N1 <= 0.0 || N2 <= 0.0 || TimeOfFlight <= 0.0)
    {
        return false;
    }
    const double CosD = FMath::Clamp(Dot(R1, R2) / (N1 * N2), -1.0, 1.0);
    double Theta = FMath::Acos(CosD);
    if (Cross(R1, R2).Z < 0.0)
    {
        Theta = TwoPi - Theta; // prograde about +Z
    }
    if (bLongWay)
    {
        Theta = TwoPi - Theta;
    }
    const double A = FMath::Sin(Theta) * FMath::Sqrt(N1 * N2 / (1.0 - FMath::Cos(Theta)));
    if (!FMath::IsFinite(A) || FMath::Abs(A) < 1e-12 * (N1 + N2))
    {
        return false;
    }
    // a start where y > 0 and F has crossed 0: z rises from -4 pi^2 until F turns positive (F rises with z)
    double Z = -4.0 * McpValidated::Pi * McpValidated::Pi + 1e-6;
    while (Z < 4.0 * McpValidated::Pi * McpValidated::Pi)
    {
        const FLambertTerms T = Terms(FDual(Z), N1, N2, A, Mu, TimeOfFlight);
        if (T.Y.V > 0.0 && T.F.V > 0.0)
        {
            break;
        }
        Z += 0.1;
    }
    Z = FMath::Max(Z - 0.1, -4.0 * McpValidated::Pi * McpValidated::Pi + 1e-6);
    for (OutIterations = 1; OutIterations <= 100; ++OutIterations)
    {
        const FLambertTerms T = Terms(FDual::Param(Z, 0), N1, N2, A, Mu, TimeOfFlight);
        if (T.Y.V <= 0.0 || T.F.D[0] == 0.0)
        {
            Z += 0.1; // y must stay positive: step on and try again
            continue;
        }
        const double Step = T.F.V / T.F.D[0];
        Z -= Step;
        if (FMath::Abs(Step) < 1e-12 * (1.0 + FMath::Abs(Z)))
        {
            break;
        }
    }
    const FLambertTerms T = Terms(FDual(Z), N1, N2, A, Mu, TimeOfFlight);
    if (OutIterations > 100 || T.Y.V <= 0.0)
    {
        return false;
    }
    const double Y = T.Y.V;
    const double F = 1.0 - Y / N1;
    const double G = A * FMath::Sqrt(Y / Mu);
    const double GDot = 1.0 - Y / N2;
    OutV1 = Scale(R2 - Scale(R1, F), 1.0 / G);
    OutV2 = Scale(Scale(R2, GDot) - R1, 1.0 / G);
    return true;
}

TArray<TV3<double>> Positions(const FSystem& System, double Time)
{
    TArray<TV3<double>> Out;
    for (const FBody& Body : System.Bodies)
    {
        TV3<double> Pos, Vel;
        StateAt(Body.El, Body.ParentMu, Time, Pos, Vel);
        Out.Add(Body.Parent == INDEX_NONE || !Out.IsValidIndex(Body.Parent) ? Pos : Out[Body.Parent] + Pos);
    }
    return Out;
}
} // namespace McpOrbit
