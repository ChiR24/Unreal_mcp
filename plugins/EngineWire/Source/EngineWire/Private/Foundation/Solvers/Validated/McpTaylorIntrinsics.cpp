// Copyright (c) 2025 EngineWire Contributors
//
// Taylor model intrinsics (see McpTaylorModel.h). For f and a model A = a + h, where a is A's constant term:
//   f(A) = sum over k <= n of f^(k)(a)/k! h^k  +  f^(n+1)(xi)/(n+1)! h^(n+1),  xi between a and a + h,
// the sum composed by Horner's rule in model arithmetic and the last term bounded by interval arithmetic over the
// bound of h (Makino and Berz 2003, section 3). Each coefficient's own rounding is added as well.

#include "Foundation/Solvers/Validated/McpTaylorModel.h"

namespace McpValidated
{
namespace
{
/** Horner's rule over h = A - a with Coefs[k] = f^(k)(a)/k!, plus Lagrange (an interval for f^(n+1)(xi)/(n+1)!). */
FTaylorModel Compose(const FTaylorModel& A, const TArray<double>& Coefs, const FInterval& Lagrange)
{
    const double Centre = A.ConstantTerm();
    const FTaylorModel H = A - Centre;
    const FInterval BoundH = H.Bound();
    if (!BoundH.IsFinite() || !Lagrange.IsFinite())
    {
        FTaylorModel Out = A.Like(Coefs[0]);
        Out.Rem = FInterval::Entire();
        return Out;
    }
    const int32 N = Coefs.Num() - 1;
    FTaylorModel Out = A.Like(Coefs[N]);
    for (int32 K = N - 1; K >= 0; --K)
    {
        Out = Out * H + Coefs[K];
    }
    // the coefficients are themselves rounded: a relative error of a few units in each, times |h|^k
    FInterval Slack(0.0);
    const double MagH = BoundH.Mag();
    double Power = 1.0;
    for (int32 K = 0; K <= N; ++K)
    {
        const double E = Up(8.0 * 1.1102230246251565e-16 * FMath::Abs(Coefs[K]) * Power);
        Slack += FInterval(-E, E);
        Power = Up(Power * MagH);
    }
    Out.Rem += Slack + Lagrange * Pow(BoundH, N + 1);
    return Out;
}

double Factorial(int32 K)
{
    double Out = 1.0;
    for (int32 Step = 2; Step <= K; ++Step)
    {
        Out *= double(Step);
    }
    return Out;
}

FTaylorModel Undefined(const FTaylorModel& A)
{
    FTaylorModel Out = A.Like(0.0);
    Out.Rem = FInterval::Entire();
    return Out;
}
} // namespace

FTaylorModel Inverse(const FTaylorModel& A)
{
    const double C = A.ConstantTerm();
    const FInterval Range = A.Bound();
    if (Range.Contains(0.0) || C == 0.0)
    {
        return Undefined(A);
    }
    // (1/x)^(k)(a)/k! = (-1)^k / a^(k+1)
    TArray<double> Coefs;
    double Term = 1.0 / C;
    for (int32 K = 0; K <= A.Order; ++K)
    {
        Coefs.Add(Term);
        Term = -Term / C;
    }
    const int32 N = A.Order;
    const FInterval Lagrange = (N % 2 == 0 ? FInterval(-1.0) : FInterval(1.0)) * Inverse(Pow(Range, N + 2));
    return Compose(A, Coefs, Lagrange);
}

FTaylorModel Sqrt(const FTaylorModel& A)
{
    const double C = A.ConstantTerm();
    const FInterval Range = A.Bound();
    if (Range.Lo <= 0.0 || C <= 0.0)
    {
        return Undefined(A);
    }
    // sqrt^(k)(a)/k! = binom(1/2, k) a^(1/2 - k)
    TArray<double> Coefs;
    double Binom = 1.0;
    const double Root = std::sqrt(C);
    double Power = Root;
    for (int32 K = 0; K <= A.Order; ++K)
    {
        Coefs.Add(Binom * Power);
        Binom *= (0.5 - double(K)) / double(K + 1);
        Power /= C;
    }
    const int32 N = A.Order;
    // binom(1/2, n+1) xi^(1/2 - (n+1)) = binom * sqrt(xi) / xi^(n+1)
    const FInterval Lagrange = FInterval(Down(Binom, 4), Up(Binom, 4)) * Sqrt(Range) * Inverse(Pow(Range, N + 1));
    return Compose(A, Coefs, Hull(Lagrange, Lagrange));
}

FTaylorModel Exp(const FTaylorModel& A)
{
    const double C = A.ConstantTerm();
    const FInterval Range = A.Bound();
    const double E = std::exp(C);
    TArray<double> Coefs;
    for (int32 K = 0; K <= A.Order; ++K)
    {
        Coefs.Add(E / Factorial(K));
    }
    return Compose(A, Coefs, Exp(Range) * Inverse(FInterval(Factorial(A.Order + 1))));
}

FTaylorModel Sin(const FTaylorModel& A)
{
    const double C = A.ConstantTerm();
    const FInterval Range = A.Bound();
    // sin^(k)(a) = sin(a + k pi/2): sin, cos, -sin, -cos
    const double S = std::sin(C);
    const double Co = std::cos(C);
    const double Cycle[4] = {S, Co, -S, -Co};
    TArray<double> Coefs;
    for (int32 K = 0; K <= A.Order; ++K)
    {
        Coefs.Add(Cycle[K % 4] / Factorial(K));
    }
    const int32 Next = (A.Order + 1) % 4;
    const FInterval Derivative = Next == 0 ? Sin(Range) : Next == 1 ? Cos(Range) : Next == 2 ? -Sin(Range) : -Cos(Range);
    return Compose(A, Coefs, Derivative * Inverse(FInterval(Factorial(A.Order + 1))));
}

FTaylorModel Cos(const FTaylorModel& A)
{
    const double C = A.ConstantTerm();
    const FInterval Range = A.Bound();
    const double S = std::sin(C);
    const double Co = std::cos(C);
    const double Cycle[4] = {Co, -S, -Co, S};
    TArray<double> Coefs;
    for (int32 K = 0; K <= A.Order; ++K)
    {
        Coefs.Add(Cycle[K % 4] / Factorial(K));
    }
    const int32 Next = (A.Order + 1) % 4;
    const FInterval Derivative = Next == 0 ? Cos(Range) : Next == 1 ? -Sin(Range) : Next == 2 ? -Cos(Range) : Sin(Range);
    return Compose(A, Coefs, Derivative * Inverse(FInterval(Factorial(A.Order + 1))));
}
FTaylorModel Atan(const FTaylorModel& A)
{
    const double C = A.ConstantTerm();
    const FInterval Range = A.Bound();
    if (!Range.IsFinite())
    {
        return Undefined(A);
    }
    // atan'(x) = g(x) = 1 / (1 + x^2), and g's Taylor coefficients about x follow from (1 + x^2) g = 1:
    //   g_0 = 1 / (1 + x^2),  g_1 = -2x g_0 / (1 + x^2),  g_k = -(2x g_(k-1) + g_(k-2)) / (1 + x^2);
    // atan's are a_0 = atan(x), a_k = g_(k-1) / k. Run in intervals: at the point a for the coefficients (their
    // rounding swept in below), and over the whole range for the Lagrange term a_(n+1)(xi) = g_n(xi) / (n+1).
    auto Coefficients = [](const FInterval& X, int32 Count, TArray<FInterval>& G) {
        const FInterval Q = FInterval(1.0) + Sqr(X);
        G.SetNum(Count);
        G[0] = Inverse(Q);
        if (Count > 1)
        {
            G[1] = -(FInterval(2.0) * X * G[0]) / Q;
        }
        for (int32 K = 2; K < Count; ++K)
        {
            G[K] = -(FInterval(2.0) * X * G[K - 1] + G[K - 2]) / Q;
        }
    };
    const int32 N = A.Order;
    TArray<FInterval> AtPoint, OverRange;
    Coefficients(FInterval(C), N, AtPoint);
    Coefficients(Range, N + 1, OverRange);
    TArray<double> Coefs = {std::atan(C)};
    FInterval Spread(-Up(4.0 * 1.1102230246251565e-16 * FMath::Abs(Coefs[0])), Up(4.0 * 1.1102230246251565e-16 * FMath::Abs(Coefs[0])));
    const double MagH = (A - C).Bound().Mag();
    double Power = 1.0;
    for (int32 K = 1; K <= N; ++K)
    {
        const FInterval Ak = AtPoint[K - 1] / FInterval(double(K));
        Coefs.Add(0.5 * (Ak.Lo + Ak.Hi));
        Power = Up(Power * MagH);
        const double Half = Up(0.5 * (Ak.Hi - Ak.Lo) * Power);
        Spread += FInterval(-Half, Half);
    }
    FTaylorModel Out = Compose(A, Coefs, OverRange[N] / FInterval(double(N + 1)));
    Out.Rem += Spread;
    return Out;
}
} // namespace McpValidated
