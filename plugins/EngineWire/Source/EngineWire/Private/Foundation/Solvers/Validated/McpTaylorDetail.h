// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Solvers/Validated/McpTaylorModel.h"

// Internals shared by the Taylor model sources of this folder: the term list every operation builds and the collect
// step that sums it, bounds the terms past the order and sweeps rounding into the remainder; and the intrinsics'
// Taylor coefficients in interval arithmetic.
namespace McpValidated
{
namespace TaylorDetail
{
constexpr double UnitRound = 1.1102230246251565e-16; // 2^-53
/** The least subnormal, 2^-1074: a product or quotient that underflows is off by up to half of it, which no bound
 *  relative to the result covers. */
constexpr double LeastSubnormal = 4.9406564584124654e-324;

/** Higham's gamma(k) = k u / (1 - k u), rounded up generously. */
inline double Gamma(int32 Ops) { return Up(2.0 * double(Ops + 1) * UnitRound); }

/** The range of the monomial Key over [-1, 1]^n: [0, 1] when every exponent is even, else [-1, 1]. */
inline FInterval MonomialRange(uint64 Key)
{
    for (int32 Var = 0; Var < MaxTaylorVars; ++Var)
    {
        if (FTaylorModel::Exponent(Key, Var) % 2 == 1)
        {
            return FInterval(-1.0, 1.0);
        }
    }
    return Key == 0 ? FInterval(1.0) : FInterval(0.0, 1.0);
}

struct FTerm
{
    uint64 Key;
    double Value;
    double Magnitude; // sum of the magnitudes of what was added into Value
    int32 Ops;
};

/** Terms sorted, equal keys summed, and the result's terms past Out.Order bounded into its remainder. */
void Collect(TArray<FTerm>& Terms, FTaylorModel& Out);
/** A's terms, each times Scale, appended. */
void Append(TArray<FTerm>& Terms, const FTaylorModel& A, double Scale);

enum class EIntrinsic : uint8
{
    Inverse,
    Sqrt,
    Exp,
    Sin,
    Cos,
    Atan
};
/** f^(k)(x)/k! for k = 0..Order and every x in X, each in outward-rounded interval arithmetic, so it holds the true
 *  coefficient whatever rounding made it (X a point for a Taylor polynomial's coefficients; the model's bound for
 *  the Lagrange term). X must lie in f's domain: no 0 for Inverse, above 0 for Sqrt. */
TArray<FInterval> Coefficients(EIntrinsic F, const FInterval& X, int32 Order);
} // namespace TaylorDetail
} // namespace McpValidated
