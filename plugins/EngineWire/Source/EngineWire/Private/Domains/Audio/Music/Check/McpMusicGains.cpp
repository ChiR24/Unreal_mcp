// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"

namespace McpMusicCheck
{
FGainRead ReadGains(const FPlayback& Play)
{
    FGainRead Out;
    const int32 K = Play.K, Blocks = Play.Blocks, BlockFrames = Play.BlockFrames, PerWindow = Out.PerWindow;
    // Gains window by window (four blocks each), by least squares over both channels, against what the same least
    // squares reads from the model's own mix (a gain ramping inside a window reads as its stem-energy weighted mean,
    // not its plain mean); each read is weighed by its precision.
    const int32 Windows = Blocks / PerWindow;
    TArray<TArray<double>> Measured, Weight, Expected;
    Measured.SetNum(K);
    Weight.SetNum(K);
    Expected.SetNum(K);
    for (int32 I = 0; I < K; ++I)
    {
        Measured[I].Init(0.0, Windows);
        Weight[I].Init(0.0, Windows);
        Expected[I].Init(0.0, Windows);
    }
    double ResidualEnergy = 0.0, TotalEnergy = 0.0;
    TArray<double> A, Bv, Bm, X, Xm;
    for (int32 Wn = 1; Wn < Windows; ++Wn)
    {
        A.Init(0.0, K * K);
        Bv.Init(0.0, K);
        Bm.Init(0.0, K);
        double WindowEnergy = 0.0;
        for (int32 N = Wn * PerWindow * BlockFrames; N < (Wn + 1) * PerWindow * BlockFrames; ++N)
        {
            for (int32 Channel = 0; Channel < 2; ++Channel)
            {
                double E[16];
                for (int32 I = 0; I < K && I < 16; ++I)
                {
                    const int32 P = Play.Position(I, N - Play.Lag);
                    E[I] = P == INDEX_NONE ? 0.0 : (Channel == 0 ? Play.Score.Stems[I].Left[P] : Play.Score.Stems[I].Right[P]);
                }
                const double Y = Channel == 0 ? Play.Left[N] : Play.Right[N];
                double Model = 0.0;
                for (int32 I = 0; I < K && I < 16; ++I)
                {
                    Model += Play.GainAt(I, N) * E[I];
                }
                for (int32 I = 0; I < K && I < 16; ++I)
                {
                    Bv[I] += E[I] * Y;
                    Bm[I] += E[I] * Model;
                    for (int32 J = 0; J < K && J < 16; ++J)
                    {
                        A[I * K + J] += E[I] * E[J];
                    }
                }
                WindowEnergy += Y * Y;
            }
        }
        TotalEnergy += WindowEnergy;
        TArray<int32> Active;
        double Loudest = 0.0;
        for (int32 I = 0; I < K; ++I)
        {
            Loudest = FMath::Max(Loudest, A[I * K + I]);
        }
        for (int32 I = 0; I < K; ++I)
        {
            if (A[I * K + I] > 1e-6 * Loudest && A[I * K + I] > 1e-9)
            {
                Active.Add(I);
            }
        }
        const int32 Na = Active.Num();
        TArray<double> Aa, Ba, Bma;
        Aa.Init(0.0, Na * Na);
        Ba.Init(0.0, Na);
        Bma.Init(0.0, Na);
        for (int32 I = 0; I < Na; ++I)
        {
            Ba[I] = Bv[Active[I]];
            Bma[I] = Bm[Active[I]];
            for (int32 J = 0; J < Na; ++J)
            {
                Aa[I * Na + J] = A[Active[I] * K + Active[J]];
            }
        }
        if (Na == 0 || !Solve(Aa, Ba, Na, X) || !Solve(Aa, Bma, Na, Xm))
        {
            ResidualEnergy += WindowEnergy;
            continue;
        }
        // The residual: what the fitted gains leave over (|y|^2 - 2 g.b + g A g, the normal equations' own terms).
        double Fit = 0.0;
        for (int32 I = 0; I < Na; ++I)
        {
            Fit += 2.0 * X[I] * Ba[I];
            for (int32 J = 0; J < Na; ++J)
            {
                Fit -= X[I] * Aa[I * Na + J] * X[J];
            }
        }
        const double Left_ = FMath::Max(0.0, WindowEnergy - Fit);
        ResidualEnergy += Left_;
        // Each gain's precision: the residual's variance over the inverse normal matrix's diagonal (stems that sound
        // alike in a window, a kick under a bass, read each other's codec error and weigh little there).
        const double Variance = FMath::Max(Left_ / FMath::Max(1, 2 * PerWindow * BlockFrames - Na), 1e-12 * WindowEnergy / (2 * PerWindow * BlockFrames) + 1e-30);
        for (int32 I = 0; I < Na; ++I)
        {
            TArray<double> Unit, Column;
            Unit.Init(0.0, Na);
            Unit[I] = 1.0;
            if (!Solve(Aa, Unit, Na, Column) || Column[I] <= 0.0)
            {
                continue;
            }
            Measured[Active[I]][Wn] = X[I];
            Expected[Active[I]][Wn] = Xm[I];
            Weight[Active[I]][Wn] = 1.0 / (Variance * Column[I]);
        }
    }
    Out.ResidualShare = TotalEnergy > 0.0 ? ResidualEnergy / TotalEnergy : 1.0;
    // The gains against the model, each window weighted by its gain's precision; the worst window read to 0.01 or
    // better is named.
    double WorstGain = 0.0, WorstAt = 0.0, SumSq = 0.0, SumW = 0.0;
    int32 WorstStem = 0;
    for (int32 Wn = 1; Wn < Windows; ++Wn)
    {
        for (int32 I = 0; I < K; ++I)
        {
            if (Weight[I][Wn] <= 0.0)
            {
                continue;
            }
            const double Error = Measured[I][Wn] - Expected[I][Wn];
            SumSq += Weight[I][Wn] * Error * Error;
            SumW += Weight[I][Wn];
            if (Weight[I][Wn] >= 1e4 && FMath::Abs(Error) > WorstGain)
            {
                WorstGain = FMath::Abs(Error);
                WorstStem = I;
                WorstAt = Wn * PerWindow * BlockFrames / Play.SR;
            }
        }
    }
    Out.Rms = SumW > 0.0 ? FMath::Sqrt(SumSq / SumW) : 1.0;
    Out.Worst = WorstGain;
    Out.WorstStem = WorstStem;
    Out.WorstAtS = WorstAt;
    return Out;
}
} // namespace McpMusicCheck
