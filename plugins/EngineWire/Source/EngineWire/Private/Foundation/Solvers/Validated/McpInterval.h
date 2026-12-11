// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

#include <cmath>

// Interval arithmetic with outward rounding (Foundation/Solvers/Validated): every result holds every real value the
// operation can take over its operands, after floating-point rounding. Each bound computed in floating point is moved
// one step outward (nextafter); a library function (exp, log, sin...), whose rounding the C library does not promise,
// is moved four steps. The Taylor models and the validated flow of this folder rest on it.
namespace McpValidated
{
constexpr double Pi = 3.14159265358979323846;

inline double Down(double X, int32 Steps = 1)
{
    for (int32 Step = 0; Step < Steps; ++Step)
    {
        X = std::nextafter(X, -HUGE_VAL);
    }
    return X;
}

inline double Up(double X, int32 Steps = 1)
{
    for (int32 Step = 0; Step < Steps; ++Step)
    {
        X = std::nextafter(X, HUGE_VAL);
    }
    return X;
}

struct FInterval
{
    double Lo = 0.0;
    double Hi = 0.0;

    FInterval() = default;
    FInterval(double Value) : Lo(Value), Hi(Value) {}
    FInterval(double InLo, double InHi) : Lo(InLo), Hi(InHi) {}

    static FInterval Entire() { return FInterval(-HUGE_VAL, HUGE_VAL); }
    static FInterval Unit() { return FInterval(-1.0, 1.0); }
    bool IsFinite() const { return std::isfinite(Lo) && std::isfinite(Hi); }
    bool IsEmpty() const { return !(Lo <= Hi); }
    double Width() const { return Up(Hi - Lo); }
    double Mid() const { return 0.5 * (Lo + Hi); }
    double Mag() const { return FMath::Max(FMath::Abs(Lo), FMath::Abs(Hi)); }
    bool Contains(double X) const { return Lo <= X && X <= Hi; }
    bool Contains(const FInterval& Other) const { return Lo <= Other.Lo && Other.Hi <= Hi; }
    /** Other lies strictly inside: the test a fixed-point proof needs. */
    bool ContainsInterior(const FInterval& Other) const { return Lo < Other.Lo && Other.Hi < Hi; }
};

inline FInterval Hull(const FInterval& A, const FInterval& B) { return FInterval(FMath::Min(A.Lo, B.Lo), FMath::Max(A.Hi, B.Hi)); }

inline FInterval operator+(const FInterval& A, const FInterval& B) { return FInterval(Down(A.Lo + B.Lo), Up(A.Hi + B.Hi)); }
inline FInterval operator-(const FInterval& A, const FInterval& B) { return FInterval(Down(A.Lo - B.Hi), Up(A.Hi - B.Lo)); }
inline FInterval operator-(const FInterval& A) { return FInterval(-A.Hi, -A.Lo); }

inline FInterval operator*(const FInterval& A, const FInterval& B)
{
    // 0 times an infinite bound is taken as 0: the other operand is a finite number in it.
    auto Times = [](double X, double Y) { return (X == 0.0 || Y == 0.0) ? 0.0 : X * Y; };
    const double P[4] = {Times(A.Lo, B.Lo), Times(A.Lo, B.Hi), Times(A.Hi, B.Lo), Times(A.Hi, B.Hi)};
    double Lo = P[0];
    double Hi = P[0];
    for (int32 Index = 1; Index < 4; ++Index)
    {
        Lo = FMath::Min(Lo, P[Index]);
        Hi = FMath::Max(Hi, P[Index]);
    }
    return FInterval(Down(Lo), Up(Hi));
}

/** 1/A; the whole line when A holds 0. */
inline FInterval Inverse(const FInterval& A)
{
    if (A.Lo <= 0.0 && A.Hi >= 0.0)
    {
        return FInterval::Entire();
    }
    return FInterval(Down(1.0 / A.Hi), Up(1.0 / A.Lo));
}

inline FInterval operator/(const FInterval& A, const FInterval& B) { return A * Inverse(B); }

inline FInterval& operator+=(FInterval& A, const FInterval& B) { return A = A + B; }

inline FInterval Sqr(const FInterval& A)
{
    const double L = A.Lo * A.Lo;
    const double H = A.Hi * A.Hi;
    if (A.Lo <= 0.0 && A.Hi >= 0.0)
    {
        return FInterval(0.0, Up(FMath::Max(L, H)));
    }
    return FInterval(Down(FMath::Min(L, H)), Up(FMath::Max(L, H)));
}

/** A to the power N, N >= 0: even powers keep 0 as their least value. */
inline FInterval Pow(const FInterval& A, int32 N)
{
    FInterval Out(1.0);
    for (int32 Step = 0; Step < N / 2; ++Step)
    {
        Out = Out * Sqr(A);
    }
    return (N % 2 == 1) ? Out * A : Out;
}

/** Square root, the part of A at or above 0 (an empty interval below). */
inline FInterval Sqrt(const FInterval& A)
{
    if (A.Hi < 0.0)
    {
        return FInterval(1.0, -1.0);
    }
    return FInterval(Down(std::sqrt(FMath::Max(0.0, A.Lo)), 4), Up(std::sqrt(A.Hi), 4));
}

inline FInterval Exp(const FInterval& A) { return FInterval(FMath::Max(0.0, Down(std::exp(A.Lo), 4)), Up(std::exp(A.Hi), 4)); }

inline FInterval Log(const FInterval& A)
{
    return A.Hi <= 0.0 ? FInterval(1.0, -1.0) : FInterval(A.Lo <= 0.0 ? -HUGE_VAL : Down(std::log(A.Lo), 4), Up(std::log(A.Hi), 4));
}

/** Sine: the ends, plus each crest and trough inside A. */
inline FInterval Sin(const FInterval& A)
{
    if (!A.IsFinite() || A.Hi - A.Lo >= 2.0 * Pi)
    {
        return FInterval(-1.0, 1.0);
    }
    const double S0 = std::sin(A.Lo);
    const double S1 = std::sin(A.Hi);
    double Lo = FMath::Min(S0, S1);
    double Hi = FMath::Max(S0, S1);
    // a crest at pi/2 + 2k pi, a trough at -pi/2 + 2k pi; the bounds of A are widened a little so a crest at an end is kept
    const double Margin = 1e-12 * (1.0 + A.Mag());
    const double FirstCrest = std::ceil((A.Lo - Margin - 0.5 * Pi) / (2.0 * Pi));
    if (0.5 * Pi + 2.0 * Pi * FirstCrest <= A.Hi + Margin)
    {
        Hi = 1.0;
    }
    const double FirstTrough = std::ceil((A.Lo - Margin + 0.5 * Pi) / (2.0 * Pi));
    if (-0.5 * Pi + 2.0 * Pi * FirstTrough <= A.Hi + Margin)
    {
        Lo = -1.0;
    }
    return FInterval(FMath::Max(-1.0, Down(Lo, 4)), FMath::Min(1.0, Up(Hi, 4)));
}

inline FInterval Cos(const FInterval& A) { return Sin(A + FInterval(Down(0.5 * Pi), Up(0.5 * Pi))); }

/** Arc tangent, increasing, so its ends. */
inline FInterval Atan(const FInterval& A) { return FInterval(Down(std::atan(A.Lo), 4), Up(std::atan(A.Hi), 4)); }
} // namespace McpValidated
