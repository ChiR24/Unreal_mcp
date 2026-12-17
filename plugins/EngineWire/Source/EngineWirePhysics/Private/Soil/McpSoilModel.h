// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Fire/McpFireExpr.h"
#include "Soil/McpSoil.h"

// Bekker's law (McpSoil.h), written once over the number type: double (a soil), FInterval (a box of soils, outward
// rounded) and McpFire::FExpr (the director Blueprint's math nodes, McpSoilRecipe.cpp), so the game runs the formula
// the proof bounds. Lengths in cm go in; the force comes out in engine units (kg cm/s^2: kN times 1e5).
namespace McpSoil
{
using McpFire::FExpr;

inline double SoilCos(double X) { return std::cos(X); }
inline double SoilAcos(double X) { return std::acos(FMath::Clamp(X, -1.0, 1.0)); }
inline double SoilPow(double X, double P) { return McpFire::FirePow(X, P); }
inline FInterval SoilCos(const FInterval& X) { return McpValidated::Cos(X); }
/** acos is decreasing: its ends swapped, each moved four steps out. */
inline FInterval SoilAcos(const FInterval& X)
{
    return FInterval(McpValidated::Down(std::acos(FMath::Clamp(X.Hi, -1.0, 1.0)), 4), McpValidated::Up(std::acos(FMath::Clamp(X.Lo, -1.0, 1.0)), 4));
}
inline FInterval SoilPow(const FInterval& X, const FInterval& P) { return McpFire::FirePow(X, P); }
inline FExpr SoilCos(const FExpr& X) { return McpFire::Node1(TEXT("Cos"), TEXT("A"), X, [](double V) { return std::cos(V); }); }
inline FExpr SoilAcos(const FExpr& X) { return McpFire::Node1(TEXT("Acos"), TEXT("A"), X, [](double V) { return std::acos(FMath::Clamp(V, -1.0, 1.0)); }); }
inline FExpr SoilPow(const FExpr& X, const FExpr& P) { return McpFire::FirePow(X, P); }

/** A plate of least side BCm and area ACm2 at sinkage Z: (kc / b + kphi) z^n over its area. */
template <typename T> T PlateForce(double BCm, double ACm2, const T& Z, const T& Kc, const T& Kphi, const T& N)
{
    const T K = Kc / T(BCm / 100.0) + Kphi;
    return K * SoilPow(Z / T(100.0), N) * T(ACm2 * 1e-4 * 1e5);
}

/** A rigid wheel (radius RCm, width BCm) resting at sinkage Z: 2 b R k times the integral over its half contact arc of
 *  (R (cos t - cos theta0))^n cos t, by WheelSteps rectangles each sampled Offset of its width in (0 left, 1 right,
 *  0.5 middle). The integrand falls along the arc, so the left sum bounds the integral above and the right below. */
template <typename T> T WheelForce(double RCm, double BCm, const T& Z, const T& Kc, const T& Kphi, const T& N, double Offset)
{
    const double R = RCm / 100.0, B = BCm / 100.0;
    const T K = Kc / T(B) + Kphi;
    const T Cos0 = T(1.0) - Z / T(RCm);
    const T Theta0 = SoilAcos(Cos0);
    T Sum = T(0.0);
    for (int32 J = 0; J < WheelSteps; ++J)
    {
        const T C = SoilCos(Theta0 * T((J + Offset) / WheelSteps));
        Sum = Sum + SoilPow(T(R) * (C - Cos0), N) * C;
    }
    return T(2.0 * B * R * 1e5) * K * Sum * Theta0 * T(1.0 / WheelSteps);
}

template <typename T> T BodyForce(const FBody& Body, const T& Z, const T& Kc, const T& Kphi, const T& N, double Offset = 0.5)
{
    return Body.Shape == EShape::Plate ? PlateForce(2.0 * FMath::Min(Body.Half.X, Body.Half.Y), 4.0 * Body.Half.X * Body.Half.Y, Z, Kc, Kphi, N)
                                       : WheelForce(Body.RadiusCm, Body.WidthCm, Z, Kc, Kphi, N, Offset);
}
} // namespace McpSoil
