// Copyright (c) 2025 EngineWire Contributors

// The tails the sweeteners' statistics read: the chi-square's (through the incomplete gamma), the binomial's (through the
// incomplete beta), the Wilson interval, and how many ticks a horizon is.

#include "Domains/Audio/Soundscape/McpSweeteners.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include <cmath>

namespace McpSweeteners
{
double GammaQ(double A, double X)
{
    // Numerical Recipes' gammq: the series for P below a + 1, Lentz's continued fraction for Q above.
    if (X <= 0.0 || A <= 0.0)
    {
        return 1.0;
    }
    const double LogFront = -X + A * FMath::Loge(X) - std::lgamma(A);
    if (X < A + 1.0)
    {
        double Sum = 1.0 / A, Term = Sum, Ap = A;
        for (int32 N = 0; N < 1000; ++N)
        {
            Ap += 1.0;
            Term *= X / Ap;
            Sum += Term;
            if (FMath::Abs(Term) < FMath::Abs(Sum) * 1e-15)
            {
                break;
            }
        }
        return FMath::Clamp(1.0 - Sum * FMath::Exp(LogFront), 0.0, 1.0);
    }
    constexpr double Tiny = 1e-300;
    double B = X + 1.0 - A, C = 1.0 / Tiny, D = 1.0 / B, H = D;
    for (int32 I = 1; I < 1000; ++I)
    {
        const double An = -I * (I - A);
        B += 2.0;
        D = An * D + B;
        D = FMath::Abs(D) < Tiny ? Tiny : D;
        C = B + An / C;
        C = FMath::Abs(C) < Tiny ? Tiny : C;
        D = 1.0 / D;
        const double Delta = D * C;
        H *= Delta;
        if (FMath::Abs(Delta - 1.0) < 1e-15)
        {
            break;
        }
    }
    return FMath::Clamp(FMath::Exp(LogFront) * H, 0.0, 1.0);
}

void Wilson(int64 K, int64 N, double Z, double& OutLow, double& OutHigh)
{
    if (N <= 0)
    {
        OutLow = 0.0;
        OutHigh = 1.0;
        return;
    }
    const double P = double(K) / N, Z2 = Z * Z, Den = 1.0 + Z2 / N;
    const double Centre = (P + Z2 / (2.0 * N)) / Den, Half = Z * FMath::Sqrt(P * (1.0 - P) / N + Z2 / (4.0 * N * N)) / Den;
    OutLow = Centre - Half;
    OutHigh = Centre + Half;
}

namespace
{
// Numerical Recipes' betacf: the continued fraction of the incomplete beta, by Lentz's method; it converges in about
// sqrt(max(a, b)) steps where x is below (a + 1) / (a + b + 2).
double BetaFraction(double A, double B, double X)
{
    constexpr double Tiny = 1e-300;
    const double Qab = A + B, Qap = A + 1.0, Qam = A - 1.0;
    double C = 1.0, D = 1.0 - Qab * X / Qap;
    D = FMath::Abs(D) < Tiny ? Tiny : D;
    D = 1.0 / D;
    double H = D;
    for (int32 M = 1; M <= 100000; ++M)
    {
        const double M2 = 2.0 * M;
        double Aa = M * (B - M) * X / ((Qam + M2) * (A + M2));
        D = 1.0 + Aa * D;
        D = FMath::Abs(D) < Tiny ? Tiny : D;
        C = 1.0 + Aa / C;
        C = FMath::Abs(C) < Tiny ? Tiny : C;
        D = 1.0 / D;
        H *= D * C;
        Aa = -(A + M) * (Qab + M) * X / ((A + M2) * (Qap + M2));
        D = 1.0 + Aa * D;
        D = FMath::Abs(D) < Tiny ? Tiny : D;
        C = 1.0 + Aa / C;
        C = FMath::Abs(C) < Tiny ? Tiny : C;
        D = 1.0 / D;
        const double Delta = D * C;
        H *= Delta;
        if (FMath::Abs(Delta - 1.0) < 1e-15)
        {
            break;
        }
    }
    return H;
}

// The regularized incomplete beta I_x(a, b).
double IncompleteBeta(double A, double B, double X)
{
    if (X <= 0.0)
    {
        return 0.0;
    }
    if (X >= 1.0)
    {
        return 1.0;
    }
    const double Front = FMath::Exp(std::lgamma(A + B) - std::lgamma(A) - std::lgamma(B) + A * FMath::Loge(X) + B * std::log1p(-X));
    return X < (A + 1.0) / (A + B + 2.0) ? FMath::Clamp(Front * BetaFraction(A, B, X) / A, 0.0, 1.0)
                                         : FMath::Clamp(1.0 - Front * BetaFraction(B, A, 1.0 - X) / B, 0.0, 1.0);
}
} // namespace

double BinomialAtLeast(int64 N, double P, int64 K)
{
    // P(X >= k) = I_p(k, n - k + 1).
    return K <= 0 ? 1.0 : K > N ? 0.0 : IncompleteBeta(double(K), double(N - K + 1), P);
}

double BinomialAtMost(int64 N, double P, int64 K)
{
    // P(X <= k) = I_(1 - p)(n - k, k + 1), read from its own side so a small tail keeps its digits.
    return K < 0 ? 0.0 : K >= N ? 1.0 : IncompleteBeta(double(N - K), double(K + 1), 1.0 - P);
}

bool Independent(const TArray<TArray<uint64>>& Fired, int32 Ticks, double P, FString& OutDetail, bool& bOutRead)
{
    bOutRead = true;
    const int32 Count = Fired.Num();
    if (Count < 2)
    {
        OutDetail = TEXT("one emitter: no other to be independent of");
        return true;
    }
    // Two emitters' events coincide on a tick as Binomial(N, p^2) when they are independent. Each pair is held two-sided
    // at 0.001 over every pair (Bonferroni): each tail of each pair at 0.0005 / pairs.
    const int64 Pairs = int64(Count) * (Count - 1) / 2;
    const double Q = P * P, Alpha = 1e-3 / (2.0 * double(Pairs));
    // The test tells dependence only when two emitters firing together on every event (N p coincidences) would stand
    // out from chance: with fewer events than that, it is not read, not passed.
    const int64 Together = int64(FMath::CeilToDouble(double(Ticks) * P));
    if (BinomialAtLeast(Ticks, Q, FMath::Max<int64>(1, Together)) >= Alpha)
    {
        OutDetail = FString::Printf(TEXT("inconclusive: over %d ticks at p %.5f an emitter plays about %lld events, too few for two that always play together to stand out from chance (give more statsHours)"),
                                    Ticks, P, static_cast<int64>(Together));
        bOutRead = false;
        return false;
    }
    int32 Fewest = MAX_int32, Most = 0;
    double Least = 1.0;
    for (int32 A = 0; A < Count; ++A)
    {
        for (int32 B = A + 1; B < Count; ++B)
        {
            int32 Both = 0;
            for (int32 W = 0; W < Fired[A].Num() && W < Fired[B].Num(); ++W)
            {
                Both += MCP_COUNT_BITS64(Fired[A][W] & Fired[B][W]);
            }
            Fewest = FMath::Min(Fewest, Both);
            Most = FMath::Max(Most, Both);
            Least = FMath::Min(Least, FMath::Min(BinomialAtLeast(Ticks, Q, Both), BinomialAtMost(Ticks, Q, Both)));
        }
    }
    OutDetail = FString::Printf(TEXT("%d emitters' events coincide %d to %d times a pair over %d ticks (N p^2 = %.2f): the least likely pair's tail %.3g, each tail held to %.3g (0.001 over both tails of %lld pairs)"),
                                Count, Fewest, Most, Ticks, double(Ticks) * Q, Least, Alpha, static_cast<int64>(Pairs));
    return Least >= Alpha;
}

bool StatsTicks(double Hours, double PeriodS, int32& OutTicks, FString& OutError)
{
    const double Exact = PeriodS > 0.0 ? FMath::RoundToDouble(Hours * 3600.0 / PeriodS) : -1.0;
    if (!(Exact >= 1.0 && Exact <= double(MaxStatsTicks))) // mcp-cap: input the call is refused; nothing is cut
    {
        OutError = FString::Printf(TEXT("statsHours %.4g on a %.4f s tick is %.0f ticks; the statistics read 1 to %lld ticks (%.2f hours at this tick)."), Hours, PeriodS, Exact,
                                   static_cast<int64>(MaxStatsTicks), PeriodS > 0.0 ? double(MaxStatsTicks) * PeriodS / 3600.0 : 0.0);
        return false;
    }
    OutTicks = int32(Exact);
    return true;
}
} // namespace McpSweeteners
