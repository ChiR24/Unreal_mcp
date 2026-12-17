// Copyright (c) 2025 EngineWire Contributors
//
// Kepler's equation and the motion it gives (McpOrbit.h). The solver is Markley's (F. L. Markley, "Kepler equation
// solver", Celestial Mechanics and Dynamical Astronomy 63, 1995, 101-111): with M reduced to [-pi, pi] and taken as
// |M|, E is the root of a cubic that interpolates Kepler's equation (Pade on sin E), then one correction of fifth order
// (Halley, then the third- and fourth-order terms of the Taylor series of the residual). The residual
// E - e sin E - M is taken as (1 - e) sin E + (E - sin E) - M, with E - sin E by its series below 0.5, so no digits
// cancel near periapsis at e close to 1. Against a 40-digit bisection over e from 0 to 1 - 2^-53 and M from 1e-16 to
// pi, E is within 4.5e-16 and the position within 6e-16 a. The director Blueprint runs the same steps
// (McpOrbitRecipe.cpp) with the plain residual, whose position is as close (E differs where it does not move the body).

#include "Orbits/McpOrbit.h"

namespace McpOrbit
{
namespace
{
constexpr double KepPi = McpValidated::Pi;
constexpr double KepTwoPi = 2.0 * McpValidated::Pi;

/** E - sin E; below 0.5 by its series (Horner, to E^17), where the difference would cancel. */
double KepEMinusSin(double E)
{
    if (FMath::Abs(E) >= 0.5)
    {
        return E - FMath::Sin(E);
    }
    const double E2 = E * E;
    double Sum = 1.0 - E2 / 272.0;
    for (const double K : {210.0, 156.0, 110.0, 72.0, 42.0, 20.0})
    {
        Sum = 1.0 - E2 / K * Sum;
    }
    return E * E2 / 6.0 * Sum;
}
} // namespace

double EccentricAnomaly(double MeanAnomaly, double Ecc)
{
    double M = FMath::Fmod(MeanAnomaly, KepTwoPi);
    M = M > KepPi ? M - KepTwoPi : M < -KepPi ? M + KepTwoPi : M;
    const double X = FMath::Abs(M);
    // Markley's starter: the cubic's real root
    const double Alpha = (3.0 * KepPi * KepPi + 1.6 * KepPi * (KepPi - X) / (1.0 + Ecc)) / (KepPi * KepPi - 6.0);
    const double D = 3.0 * (1.0 - Ecc) + Alpha * Ecc;
    const double Q = 2.0 * Alpha * D * (1.0 - Ecc) - X * X;
    const double R = 3.0 * Alpha * D * (D - 1.0 + Ecc) * X + X * X * X;
    const double W = FMath::Pow(FMath::Abs(R) + FMath::Sqrt(Q * Q * Q + R * R), 2.0 / 3.0);
    const double E1 = (2.0 * R * W / (W * W + W * Q + Q * Q) + X) / D;
    // one fifth-order correction
    const double S = FMath::Sin(E1), C = FMath::Cos(E1);
    const double F0 = (1.0 - Ecc) * S + KepEMinusSin(E1) - X;
    const double F1 = 1.0 - Ecc * C, F2 = Ecc * S, F3 = Ecc * C, F4 = -F2;
    const double D3 = -F0 / (F1 - 0.5 * F0 * F2 / F1);
    const double D4 = -F0 / (F1 + 0.5 * D3 * F2 + D3 * D3 * F3 / 6.0);
    const double D5 = -F0 / (F1 + 0.5 * D4 * F2 + D4 * D4 * F3 / 6.0 + D4 * D4 * D4 * F4 / 24.0);
    return M < 0.0 ? -(E1 + D5) : E1 + D5;
}

void Shape(FBody& Body)
{
    Body.B = Body.El.A * FMath::Sqrt(1.0 - Body.El.E * Body.El.E);
    Body.N = MeanMotion(Body.El.A, Body.ParentMu);
    Axes(Body.El, Body.P, Body.Q);
}

void StateAt(const FBody& Body, double Time, TV3<double>& Pos, TV3<double>& Vel)
{
    const double E = EccentricAnomaly(Body.El.M0 + Body.N * Time, Body.El.E);
    const double S = FMath::Sin(E), C = FMath::Cos(E);
    const double Denominator = 1.0 - Body.El.E * C;
    Pos = Scale(Body.P, Body.El.A * (C - Body.El.E)) + Scale(Body.Q, Body.B * S);
    Vel = Scale(Body.P, -Body.El.A * Body.N * S / Denominator) + Scale(Body.Q, Body.B * Body.N * C / Denominator);
}

TArray<TV3<double>> Positions(const FSystem& System, double Time)
{
    TArray<TV3<double>> Out;
    for (const FBody& Body : System.Bodies)
    {
        TV3<double> Pos, Vel;
        StateAt(Body, Time, Pos, Vel);
        Out.Add(Body.Parent == INDEX_NONE || !Out.IsValidIndex(Body.Parent) ? Pos : Out[Body.Parent] + Pos);
    }
    return Out;
}
} // namespace McpOrbit
