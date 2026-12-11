// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweeteners.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include <cmath>

#if MCP_HAS_SWEETENERS
#include "MetasoundArrayRandomNode.h"
#endif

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

#if MCP_HAS_SWEETENERS
namespace
{
// Pearson's chi-square of observed against expected counts, pooling the bins under five expected into their
// neighbour; its upper tail.
double ChiSquareTail(const TArray<double>& Observed, const TArray<double>& Expected, int32 Constraints, int32& OutBins, double& OutStatistic)
{
    TArray<double> O, E;
    double AccO = 0.0, AccE = 0.0;
    for (int32 I = 0; I < Observed.Num(); ++I)
    {
        AccO += Observed[I];
        AccE += Expected[I];
        if (AccE >= 5.0)
        {
            O.Add(AccO);
            E.Add(AccE);
            AccO = AccE = 0.0;
        }
    }
    if (AccE > 0.0 && E.Num())
    {
        O.Last() += AccO;
        E.Last() += AccE;
    }
    OutStatistic = 0.0;
    for (int32 I = 0; I < E.Num(); ++I)
    {
        OutStatistic += FMath::Square(O[I] - E[I]) / E[I];
    }
    OutBins = E.Num();
    const int32 Df = OutBins - Constraints;
    return Df > 0 ? GammaQ(0.5 * Df, 0.5 * OutStatistic) : 1.0;
}
} // namespace

McpMusicCheck::FChecked Statistics(const FWritten& Written, const FSpec& Spec, const TArray<int32>& SeedList, double Hours)
{
    McpMusicCheck::FChecked C;
    const int32 K = Spec.Sounds.Num();
    const int32 Ticks = FMath::Clamp(FMath::RoundToInt(Hours * 3600.0 / FMath::Max(1e-3, double(float(Written.PeriodS)))), 1, 4000000);
    const double P = double(float(Written.Probability));
    const int32 Order = EffectiveNoRepeats(Written.NoRepeats, K);
    // Each seed's replay is read as it is drawn, and only the ticks it fired on are kept (a bit a tick) for the
    // independence test, so what the replays hold and cost stays linear in the seeds however many hours are read.
    TArray<TArray<uint64>> Fired;
    // Rate: each emitter's events of its ticks, the 99.9% Wilson interval around them against the asked p.
    TArray<FString> Rates;
    bool bRates = SeedList.Num() > 0;
    TArray<double> Gaps, Picks;
    Picks.Init(0.0, K);
    bool bOrder = true;
    FString Repeat;
    for (int32 S = 0; S < SeedList.Num(); ++S)
    {
        const TArray<int32> Drawn = Draws(Written, K, SeedList[S], Ticks);
        TArray<uint64>& Bits = Fired.AddDefaulted_GetRef();
        Bits.Init(0, (Ticks + 63) / 64);
        int32 Heads = 0;
        int32 Last = INDEX_NONE;
        TArray<int32> Sequence;
        for (int32 T = 0; T < Ticks; ++T)
        {
            if (Drawn[T] == INDEX_NONE)
            {
                continue;
            }
            Bits[T / 64] |= uint64(1) << (T % 64);
            ++Heads;
            if (Last != INDEX_NONE)
            {
                const int32 Gap = T - Last;
                if (Gaps.Num() < Gap)
                {
                    Gaps.SetNumZeroed(Gap);
                }
                Gaps[Gap - 1] += 1.0;
            }
            Last = T;
            Picks[Drawn[T]] += 1.0;
            // The no-repeat order: none of the last Order picks comes again.
            for (int32 Back = 1; Back <= Order && Back <= Sequence.Num(); ++Back)
            {
                if (Sequence[Sequence.Num() - Back] == Drawn[T] && bOrder)
                {
                    bOrder = false;
                    Repeat = FString::Printf(TEXT("seed %d repeats one-shot %d after %d picks"), SeedList[S], Drawn[T], Back);
                }
            }
            Sequence.Add(Drawn[T]);
        }
        double Low = 0.0, High = 1.0;
        Wilson(Heads, Ticks, 3.29, Low, High);
        bRates = bRates && P >= Low && P <= High;
        if (Rates.Num() < 4)
        {
            Rates.Add(FString::Printf(TEXT("seed %d: %d of %d ticks (%.2f a minute), p in [%.5f, %.5f]"), SeedList[S], Heads, Ticks, Heads * 60.0 / (Ticks * double(float(Written.PeriodS))), Low, High));
        }
    }
    C.Add(TEXT("rate"), bRates, FString::Printf(TEXT("p %.5f a tick of %.4f s, %.2f a minute (%.2f asked); %s"), P, double(float(Written.PeriodS)), 60.0 * P / double(float(Written.PeriodS)),
                                                Spec.RatePerMinute, *FString::Join(Rates, TEXT("; "))));

    // Gaps: geometric, P(gap = g) = (1 - p)^(g - 1) p.
    double Pairs = 0.0;
    for (const double G : Gaps)
    {
        Pairs += G;
    }
    TArray<double> Expected;
    for (int32 G = 1; G <= Gaps.Num(); ++G)
    {
        Expected.Add(Pairs * FMath::Pow(1.0 - P, G - 1) * P);
    }
    if (Expected.Num())
    {
        Expected.Last() += Pairs * FMath::Pow(1.0 - P, Gaps.Num()); // the tail past the longest gap seen
    }
    int32 Bins = 0;
    double Chi = 0.0;
    const double GapTail = ChiSquareTail(Gaps, Expected, 1, Bins, Chi);
    C.Add(TEXT("gaps"), Pairs > 0 && GapTail >= 1e-3, FString::Printf(TEXT("%.0f gaps between events against the geometric law: chi-square %.2f on %d bins, p-value %.4f"), Pairs, Chi, Bins, GapTail));

    // Picks: by weight when nothing is held back; with a no-repeat order the marginal shares are the picker's own, so
    // the engine's picker on another seed (four times the draws) is the reference, and the test is of homogeneity.
    TArray<double> Share;
    Share.Init(0.0, K);
    double Total = 0.0;
    for (const double Each : Picks)
    {
        Total += Each;
    }
    if (Order == 0)
    {
        double Sum = 0.0;
        for (int32 I = 0; I < K; ++I)
        {
            Share[I] = Written.Weights.Num() ? FMath::Max(0.f, Written.Weights[I % Written.Weights.Num()]) : 1.0;
            Sum += Share[I];
        }
        for (double& Each : Share)
        {
            Each = Sum > 0.0 ? Each / Sum : 1.0 / K;
        }
    }
    else
    {
        Metasound::FArrayRandomGet Reference(0x5EED, K, Written.Weights, Written.NoRepeats);
        const int32 Draw = FMath::Max(1000, 4 * int32(Total));
        for (int32 I = 0; I < Draw; ++I)
        {
            Share[Reference.NextValue()] += 1.0 / Draw;
        }
    }
    TArray<double> Want, Shares;
    for (int32 I = 0; I < K; ++I)
    {
        Want.Add(Total * Share[I]);
        Shares.Add(Total > 0.0 ? Picks[I] / Total : 0.0);
    }
    // A reference drawn rather than exact widens the statistic by (1 + 1/4); scaled back so the tail stays honest.
    const double PickTail = ChiSquareTail(Picks, Want, 1, Bins, Chi);
    const double Tail = Order == 0 ? PickTail : GammaQ(0.5 * FMath::Max(1, Bins - 1), 0.5 * Chi / 1.25);
    TArray<FString> Parts;
    for (int32 I = 0; I < K && I < 8; ++I)
    {
        Parts.Add(FString::Printf(TEXT("%s %.3f (%.3f)"), *FPaths::GetBaseFilename(Spec.Sounds[I].Path), Shares[I], Share[I]));
    }
    C.Add(TEXT("picks"), Total > 0 && Tail >= 1e-3,
          FString::Printf(TEXT("%.0f picks, shares heard (expected%s): %s; chi-square p-value %.4f"), Total, Order == 0 ? TEXT(", by weight") : TEXT(", the picker's own with its no-repeat order"),
                          *FString::Join(Parts, TEXT(", ")), Tail));
    C.Add(TEXT("no repeats"), bOrder, bOrder ? FString::Printf(TEXT("no one-shot comes again within %d picks (the order as the engine clamps %d for %d one-shots)"), Order, Written.NoRepeats, K) : Repeat);

    // Independence: two emitters' events coincide on a tick N p^2 times when their sequences are independent.
    double WorstZ = 0.0;
    for (int32 A = 0; A < Fired.Num(); ++A)
    {
        for (int32 B = A + 1; B < Fired.Num(); ++B)
        {
            int32 Both = 0;
            for (int32 W = 0; W < Fired[A].Num(); ++W)
            {
                Both += MCP_COUNT_BITS64(Fired[A][W] & Fired[B][W]);
            }
            const double Mean = Ticks * P * P, Sd = FMath::Sqrt(FMath::Max(1e-12, Ticks * P * P * (1.0 - P * P)));
            WorstZ = FMath::Max(WorstZ, FMath::Abs(Both - Mean) / Sd);
        }
    }
    C.Add(TEXT("independence"), WorstZ <= 4.0,
          Fired.Num() < 2 ? FString(TEXT("one emitter")) : FString::Printf(TEXT("%d emitters' events coincide as independent ones would: worst pair %.2f standard deviations from N p^2"), Fired.Num(), WorstZ));
    return C;
}
#endif
} // namespace McpSweeteners
