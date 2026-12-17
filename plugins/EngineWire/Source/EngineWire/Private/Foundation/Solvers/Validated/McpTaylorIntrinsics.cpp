// Copyright (c) 2025 EngineWire Contributors
//
// Taylor model intrinsics (see McpTaylorModel.h). For f and a model A = a + h, where a is A's constant term:
//   f(A) = sum over k <= n of f^(k)(a)/k! h^k  +  f^(n+1)(xi)/(n+1)! h^(n+1),  xi between a and a + h,
// the sum composed by Horner's rule in model arithmetic and the last term bounded by interval arithmetic over the
// bound of h (Makino and Berz 2003, section 3). Each coefficient f^(k)(a)/k! is computed in interval arithmetic
// (TaylorDetail::Coefficients), so its rounding is enclosed however many operations made it; Horner runs on its
// midpoint, and how far the coefficient may lie from that midpoint, times |h|^k, goes into the remainder. The
// Lagrange term's f^(n+1)(xi)/(n+1)! is the same recurrence run over the model's whole bound.

#include "Foundation/Solvers/Validated/McpTaylorDetail.h"

namespace McpValidated
{
namespace TaylorDetail
{
TArray<FInterval> Coefficients(EIntrinsic F, const FInterval& X, int32 Order)
{
    TArray<FInterval> Out;
    if (F == EIntrinsic::Inverse)
    {
        // (1/x)^(k)/k! = (-1)^k / x^(k+1)
        FInterval Term = Inverse(X);
        for (int32 K = 0; K <= Order; ++K)
        {
            Out.Add(Term);
            Term = -Term / X;
        }
    }
    else if (F == EIntrinsic::Sqrt)
    {
        // sqrt^(k)/k! = binom(1/2, k) x^(1/2 - k)
        FInterval Binom(1.0);
        FInterval Power = Sqrt(X);
        for (int32 K = 0; K <= Order; ++K)
        {
            Out.Add(Binom * Power);
            Binom = Binom * FInterval(0.5 - double(K)) / FInterval(double(K + 1));
            Power = Power / X;
        }
    }
    else if (F == EIntrinsic::Atan)
    {
        // atan'(x) = g(x) = 1 / (1 + x^2), and g's Taylor coefficients follow from (1 + x^2) g = 1:
        //   g_0 = 1 / (1 + x^2),  g_1 = -2x g_0 / (1 + x^2),  g_k = -(2x g_(k-1) + g_(k-2)) / (1 + x^2);
        // atan's are a_0 = atan(x), a_k = g_(k-1) / k
        const FInterval Q = FInterval(1.0) + Sqr(X);
        TArray<FInterval> G;
        Out.Add(Atan(X));
        for (int32 K = 1; K <= Order; ++K)
        {
            G.Add(K == 1 ? Inverse(Q) : K == 2 ? -(FInterval(2.0) * X * G[0]) / Q : -(FInterval(2.0) * X * G[K - 2] + G[K - 3]) / Q);
            Out.Add(G[K - 1] / FInterval(double(K)));
        }
    }
    else
    {
        // exp^(k) = exp; sin^(k)(x) = sin(x + k pi/2): sin, cos, -sin, -cos; cos^(k) = sin^(k+1). Then 1/k!, one
        // factor at a time.
        FInterval Cycle[4];
        if (F == EIntrinsic::Exp)
        {
            Cycle[0] = Cycle[1] = Cycle[2] = Cycle[3] = Exp(X);
        }
        else
        {
            const FInterval S = Sin(X);
            const FInterval C = Cos(X);
            const FInterval Turn[4] = {S, C, -S, -C};
            for (int32 K = 0; K < 4; ++K)
            {
                Cycle[K] = Turn[(K + (F == EIntrinsic::Cos ? 1 : 0)) % 4];
            }
        }
        FInterval OverFactorial(1.0);
        for (int32 K = 0; K <= Order; ++K)
        {
            OverFactorial = K > 1 ? OverFactorial / FInterval(double(K)) : OverFactorial;
            Out.Add(Cycle[K % 4] * OverFactorial);
        }
    }
    return Out;
}
} // namespace TaylorDetail

namespace
{
using TaylorDetail::EIntrinsic;

/** Horner's rule over h = A - a with Coefs[k] enclosing f^(k)(a)/k!, plus Lagrange (an interval for f^(n+1)(xi)/(n+1)!). */
FTaylorModel Compose(const FTaylorModel& A, const TArray<FInterval>& Coefs, const FInterval& Lagrange)
{
    const FTaylorModel H = A - A.ConstantTerm();
    const FInterval BoundH = H.Bound();
    const int32 N = Coefs.Num() - 1;
    TArray<double> Mids;
    bool bFinite = BoundH.IsFinite() && Lagrange.IsFinite();
    for (int32 K = 0; bFinite && K <= N; ++K)
    {
        Mids.Add(Coefs[K].Mid());
        bFinite = Coefs[K].IsFinite() && std::isfinite(Mids[K]);
    }
    if (!bFinite)
    {
        FTaylorModel Out = A.Like(0.0);
        Out.Rem = FInterval::Entire();
        return Out;
    }
    FTaylorModel Out = A.Like(Mids[N]);
    for (int32 K = N - 1; K >= 0; --K)
    {
        Out = Out * H + Mids[K];
    }
    // the true coefficient lies in Coefs[k], so within Off of the midpoint Horner used: Off |h|^k, rounded up, for each
    FInterval Slack(0.0);
    const double MagH = BoundH.Mag();
    double Power = 1.0;
    for (int32 K = 0; K <= N; ++K)
    {
        const double Off = FMath::Max(Up(Coefs[K].Hi - Mids[K]), Up(Mids[K] - Coefs[K].Lo));
        const double E = Up(Off * Power);
        Slack += FInterval(-E, E);
        Power = Up(Power * MagH);
    }
    Out.Rem += Slack + Lagrange * Pow(BoundH, N + 1);
    return Out;
}

/** f(A) for an A whose whole bound Range lies in f's domain: the coefficients at A's constant term, and the next one
 *  over Range for the Lagrange term. */
FTaylorModel Intrinsic(const FTaylorModel& A, const FInterval& Range, EIntrinsic F)
{
    const TArray<FInterval> Coefs = TaylorDetail::Coefficients(F, FInterval(A.ConstantTerm()), A.Order);
    return Compose(A, Coefs, TaylorDetail::Coefficients(F, Range, A.Order + 1)[A.Order + 1]);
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
    const FInterval Range = A.Bound();
    return Range.Contains(0.0) || A.ConstantTerm() == 0.0 ? Undefined(A) : Intrinsic(A, Range, EIntrinsic::Inverse);
}

FTaylorModel Sqrt(const FTaylorModel& A)
{
    const FInterval Range = A.Bound();
    return Range.Lo <= 0.0 || A.ConstantTerm() <= 0.0 ? Undefined(A) : Intrinsic(A, Range, EIntrinsic::Sqrt);
}

FTaylorModel Exp(const FTaylorModel& A) { return Intrinsic(A, A.Bound(), EIntrinsic::Exp); }

FTaylorModel Sin(const FTaylorModel& A) { return Intrinsic(A, A.Bound(), EIntrinsic::Sin); }

FTaylorModel Cos(const FTaylorModel& A) { return Intrinsic(A, A.Bound(), EIntrinsic::Cos); }

FTaylorModel Atan(const FTaylorModel& A)
{
    const FInterval Range = A.Bound();
    return Range.IsFinite() ? Intrinsic(A, Range, EIntrinsic::Atan) : Undefined(A);
}
} // namespace McpValidated
