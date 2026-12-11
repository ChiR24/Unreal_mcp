// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"

// The gust proof's quadratic Lyapunov function (McpFlightEllipsoid.cpp), over the scaled longitudinal states
// x = ((u, w, q, theta) - trim) / StateScale.
namespace McpFlight
{
namespace Ellipsoid
{
constexpr double StateScale[4] = {100.0, 100.0, 0.1, 0.1}; // cm/s, cm/s, rad/s, rad: one unit of each scaled state

/** V(x) = x^T P x with P = L L^T, P^-1 and L^-T, and the largest (dV/dt) / V of the linear motion. */
struct FEllipsoid
{
    double P[4][4] = {}, Pi[4][4] = {}, L[4][4] = {}, LinvT[4][4] = {};
    double Rate = 0.0;
};

/** The scaled rate of the full model at the scaled state X. */
using FField = TFunctionRef<void(const double* X, double* OutRate)>;

/** The ellipsoid that holds the segment of first instants g Dir, |g| <= Gust, tightest in the angle of attack, from
 *  A^T P + P A = -Q over diagonal weights Q (a pattern search over their logarithms), with V falling at least at the
 *  rate Margin under the linear motion and, at the points sampled on its surface, under Field. False when A is not
 *  stable. */
bool Shape(const double A[4][4], const double Dir[4], double Gust, double Margin, const TState<double>& At, FField Field, FEllipsoid& Out);

/** The exact bounds on tan(alpha) = w / u over V <= Level; false when u could reach 0 there. */
bool TanBounds(const FEllipsoid& E, double Level, const TState<double>& At, double& OutHi, double& OutLo);

/** The smallest level whose ellipsoid holds g Dir for every |g| <= Gust. */
double Holding(const FEllipsoid& E, const double Dir[4], double Gust);
} // namespace Ellipsoid
} // namespace McpFlight
