// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// 4 x 4 matrix work for the gust proof's Lyapunov function (McpFlightMatrix.cpp).
namespace McpFlight
{
namespace Matrix4
{
/** P = L L^T; false when P is not positive definite (the linearization is not stable). */
bool Cholesky(const double P[4][4], double L[4][4]);

/** P from A^T P + P A = -diag(Q) (the 16 entries as one linear system); false when A is not stable enough to solve it. */
bool Lyapunov(const double A[4][4], const double Q[4], double P[4][4]);

/** P^-1 by columns; false when P is singular to working precision. */
bool Inverse(const double P[4][4], double Out[4][4]);

/** The largest eigenvalue of a symmetric 4 x 4 matrix (cyclic Jacobi rotations). */
double LargestEigen(double M[4][4]);

/** The largest (dV/dt) / V of the linear motion x' = Av x, V = x^T P x: the largest eigenvalue of
 *  L^-1 (Av^T P + P Av) L^-T, with P = L L^T. */
double LargestRate(const double Av[4][4], const double P[4][4], const double L[4][4]);
} // namespace Matrix4
} // namespace McpFlight
