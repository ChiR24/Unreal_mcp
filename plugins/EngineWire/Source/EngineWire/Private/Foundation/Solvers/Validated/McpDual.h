// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

#include <cmath>

// Dual numbers (Foundation/Solvers/Validated): forward-mode automatic differentiation. A value carries its derivatives
// with respect to up to MaxDualParams parameters, and every operation applies the chain rule exactly, so a model
// written once as a template over its number type gives its exact Jacobian (no finite-difference step to choose) when
// run on FDual. McpDualTune fits a model's parameters with it; the physics tracks write their models over a number
// type T and run them on double, FDual and FTaylorModel alike.
namespace McpValidated
{
constexpr int32 MaxDualParams = 12;

struct FDual
{
    double V = 0.0;
    double D[MaxDualParams] = {};

    FDual() = default;
    FDual(double Value) : V(Value) {}
    /** Parameter Index of the tuning, valued Value: its derivative by itself is 1. */
    static FDual Param(double Value, int32 Index)
    {
        FDual Out(Value);
        Out.D[Index] = 1.0;
        return Out;
    }
};

namespace DualDetail
{
/** f(A) given f(A.V) and f'(A.V): the chain rule. */
inline FDual Chain(const FDual& A, double Value, double Slope)
{
    FDual Out(Value);
    for (int32 Index = 0; Index < MaxDualParams; ++Index)
    {
        Out.D[Index] = Slope * A.D[Index];
    }
    return Out;
}
} // namespace DualDetail

inline FDual operator+(const FDual& A, const FDual& B)
{
    FDual Out(A.V + B.V);
    for (int32 Index = 0; Index < MaxDualParams; ++Index)
    {
        Out.D[Index] = A.D[Index] + B.D[Index];
    }
    return Out;
}

inline FDual operator-(const FDual& A, const FDual& B)
{
    FDual Out(A.V - B.V);
    for (int32 Index = 0; Index < MaxDualParams; ++Index)
    {
        Out.D[Index] = A.D[Index] - B.D[Index];
    }
    return Out;
}

inline FDual operator-(const FDual& A) { return DualDetail::Chain(A, -A.V, -1.0); }

inline FDual operator*(const FDual& A, const FDual& B)
{
    FDual Out(A.V * B.V);
    for (int32 Index = 0; Index < MaxDualParams; ++Index)
    {
        Out.D[Index] = A.D[Index] * B.V + A.V * B.D[Index];
    }
    return Out;
}

inline FDual operator/(const FDual& A, const FDual& B)
{
    const double Q = A.V / B.V;
    FDual Out(Q);
    for (int32 Index = 0; Index < MaxDualParams; ++Index)
    {
        Out.D[Index] = (A.D[Index] - Q * B.D[Index]) / B.V;
    }
    return Out;
}

inline FDual& operator+=(FDual& A, const FDual& B) { return A = A + B; }
inline FDual& operator-=(FDual& A, const FDual& B) { return A = A - B; }
inline FDual& operator*=(FDual& A, const FDual& B) { return A = A * B; }
inline bool operator<(const FDual& A, const FDual& B) { return A.V < B.V; }
inline bool operator>(const FDual& A, const FDual& B) { return A.V > B.V; }

inline FDual Sqrt(const FDual& A)
{
    const double Root = std::sqrt(A.V);
    return DualDetail::Chain(A, Root, Root > 0.0 ? 0.5 / Root : 0.0);
}
inline FDual Exp(const FDual& A)
{
    const double E = std::exp(A.V);
    return DualDetail::Chain(A, E, E);
}
inline FDual Log(const FDual& A) { return DualDetail::Chain(A, std::log(A.V), 1.0 / A.V); }
inline FDual Sin(const FDual& A) { return DualDetail::Chain(A, std::sin(A.V), std::cos(A.V)); }
inline FDual Cos(const FDual& A) { return DualDetail::Chain(A, std::cos(A.V), -std::sin(A.V)); }
inline FDual Atan(const FDual& A) { return DualDetail::Chain(A, std::atan(A.V), 1.0 / (1.0 + A.V * A.V)); }
inline FDual Tanh(const FDual& A)
{
    const double T = std::tanh(A.V);
    return DualDetail::Chain(A, T, 1.0 - T * T);
}
inline FDual Abs(const FDual& A) { return A.V < 0.0 ? -A : A; }
inline FDual Pow(const FDual& A, double P) { return DualDetail::Chain(A, std::pow(A.V, P), P * std::pow(A.V, P - 1.0)); }

inline FDual Atan2(const FDual& Y, const FDual& X)
{
    const double R2 = X.V * X.V + Y.V * Y.V;
    FDual Out(std::atan2(Y.V, X.V));
    for (int32 Index = 0; Index < MaxDualParams; ++Index)
    {
        Out.D[Index] = R2 > 0.0 ? (X.V * Y.D[Index] - Y.V * X.D[Index]) / R2 : 0.0;
    }
    return Out;
}

inline FDual Min(const FDual& A, const FDual& B) { return A.V <= B.V ? A : B; }
inline FDual Max(const FDual& A, const FDual& B) { return A.V >= B.V ? A : B; }

// The same names on double, so a model template compiles on plain numbers too.
inline double Sqrt(double A) { return std::sqrt(A); }
inline double Exp(double A) { return std::exp(A); }
inline double Log(double A) { return std::log(A); }
inline double Sin(double A) { return std::sin(A); }
inline double Cos(double A) { return std::cos(A); }
inline double Atan(double A) { return std::atan(A); }
inline double Tanh(double A) { return std::tanh(A); }
inline double Abs(double A) { return std::fabs(A); }
inline double Pow(double A, double P) { return std::pow(A, P); }
inline double Atan2(double Y, double X) { return std::atan2(Y, X); }
inline double Min(double A, double B) { return A <= B ? A : B; }
inline double Max(double A, double B) { return A >= B ? A : B; }

/** The plain value of any number type a model runs on. */
inline double ValueOf(double A) { return A; }
inline double ValueOf(const FDual& A) { return A.V; }
} // namespace McpValidated
