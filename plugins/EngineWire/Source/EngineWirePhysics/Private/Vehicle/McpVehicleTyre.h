// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Validated/McpDual.h"
#include "Foundation/Solvers/Validated/McpTaylorModel.h"

// A tyre's lateral force curve as Chaos runs it, and the Pacejka Magic Formula that compile_vehicle fits and writes into
// it (McpVehicleTyre.cpp):
//   Chaos's LateralSlipGraph: FChaosVehicleWheel samples the wheel's curve at X = 0, MaxTime / 20, ... while X <= MaxTime
//     (float steps), times 10000, and FGraph::EvaluateY interpolates those samples linearly at the slip angle in
//     degrees, holding the end values outside them (ChaosVehiclesCore VehicleUtility.cpp);
//   the Magic Formula (H. B. Pacejka and E. Bakker, "The Magic Formula Tyre Model", Vehicle System Dynamics 21, 1992):
//     Fy / Fz = D sin(C atan(B a - E (B a - atan(B a)))), a the slip angle in radians: B the stiffness factor, C the
//     shape, D the peak friction, E the curvature; the cornering stiffness is B C D Fz.
namespace McpVehicle
{
struct FPacejka
{
    double B = 10.0, C = 1.3, D = 1.0, E = 0.97;
};

/** The Magic Formula's Fy / Fz at slip angle Alpha (radians), every factor double or dual. */
template <typename T, typename TC, typename TD, typename TE>
T MagicFormulaOf(const T& B, const TC& C, const TD& D, const TE& E, const T& Alpha)
{
    const T Ba = B * Alpha;
    return McpValidated::Sin(McpValidated::Atan(Ba - (Ba - McpValidated::Atan(Ba)) * E) * C) * D;
}

/** The same with P's shape, peak and curvature and the stiffness factor B. */
template <typename T>
T MagicFormula(const T& B, const FPacejka& P, const T& Alpha)
{
    return MagicFormulaOf(B, P.C, P.D, P.E, Alpha);
}

/** A graph as Chaos samples it: X in degrees, Y the force (kg cm/s^2). */
struct FGraph
{
    TArray<double> X, Y;
    bool IsEmpty() const { return Y.Num() < 2; }
    double Step() const { return (X.Last() - X[0]) / (X.Num() - 1); }
    /** The largest slope (force per radian) and how far Chaos's interpolation strays from the uniform knots it steps by. */
    double MaxSlopeRad() const;
    double Slack() const;
};

/** Chaos's FGraph::EvaluateY of Y over the sample points X at Deg degrees (Deg and Y double or dual). */
template <typename T, typename TY>
T GraphAt(const TArray<double>& X, const TArray<TY>& Y, const T& Deg)
{
    const double At = McpValidated::ValueOf(Deg), Step = (X.Last() - X[0]) / (X.Num() - 1);
    const double Start = (At - X[0]) / Step;
    if (At <= X[0] || Start < 0.0)
    {
        return Deg * 0.0 + Y[0];
    }
    const int32 K = At >= X.Last() ? Y.Num() - 1 : static_cast<int32>(Start);
    if (K >= Y.Num() - 1)
    {
        return Deg * 0.0 + Y.Last();
    }
    const T Ramp = (Deg - X[K]) / Step;
    return (1.0 - Ramp) * Y[K] + Ramp * Y[K + 1];
}

/** The graph G over a validated box at the slip angle Deg (degrees, a Taylor model): the line through its uniform knots
 *  as a first segment plus a hinge at each later knot (the slope's change there, the last back to flat), each hinge
 *  relaxed by its chord where the box holds the knot; with bOdd mirrored through no slip for a signed Deg (Chaos takes
 *  the graph at |slip| and signs the force by vy). Widened by how far Chaos's interpolation strays from those knots. */
McpValidated::FTaylorModel GraphModel(const FGraph& G, const McpValidated::FTaylorModel& Deg, bool bOdd);

/** The points Chaos samples a curve whose last key is at MaxTime (degrees) at, in its own float steps. */
TArray<double> ChaosSamplePoints(double MaxTime);

/** The least slip range from MinDeg on that a written graph keeps its own samples at: a multiple of 20 / 64 degree, so
 *  Chaos's float steps (a twentieth of it each) are exact and the last lands on it, and a graph keyed at
 *  ChaosSamplePoints(of it) is sampled by Chaos at its keys. */
double GraphSpanDeg(double MinDeg);

/** A Magic Formula fitted to measured (slip angle in degrees, Fy / Fz) samples by Levenberg-Marquardt on dual numbers
 *  (McpValidated::Tune), from Start. Rms is the fit's root-mean-square error in Fy / Fz. */
struct FTyreFit
{
    bool bOk = false;
    FString Why;
    FPacejka Tyre;
    double Rms = 0.0;
    int32 Iterations = 0;
};
FTyreFit FitMagicFormula(const TArray<FVector2D>& Samples, const FPacejka& Start);

/** The graph Chaos runs for Tyre at the nominal load Fz (kg cm/s^2) with B scaled by Scale: at its sample points to
 *  MaxDeg (Y double or dual). */
template <typename T>
TArray<T> TyreGraph(const FPacejka& Tyre, double Fz, const TArray<double>& X, const T& Scale)
{
    TArray<T> Y;
    for (const double Deg : X)
    {
        Y.Add(MagicFormula(Scale * Tyre.B, Tyre, Scale * 0.0 + FMath::DegreesToRadians(Deg)) * Fz);
    }
    return Y;
}
} // namespace McpVehicle
