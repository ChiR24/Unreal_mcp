// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"

namespace McpMusicCheck
{
FPlayback::FPlayback(const FWritten& InWritten, const McpMusicScore::FScore& InScore, int32 InBlockFrames, const TArray<FRequest>& Requests, const TArray<float>& InLeft,
                     const TArray<float>& InRight)
    : Written(InWritten), Score(InScore), Left(InLeft), Right(InRight), BlockFrames(InBlockFrames)
{
    K = FMath::Min(Written.Stems.Num(), Score.Stems.Num());
    Frames = FMath::Min(Left.Num(), Right.Num());
    SR = Score.SampleRate;
    Blocks = Frames / FMath::Max(1, BlockFrames);
    for (int32 I = 0; I < K; ++I)
    {
        Loops.Add(EngineLoop(Written.Stems[I], Score.Stems[I].Frames, SR));
    }
    if (K > 0 && Blocks > 0)
    {
        Predicted = PredictBlocks(Written, BlockFrames, SR, Requests, Frames);
    }
}

int32 FPlayback::Position(int32 I, int32 N) const
{
    if (N < 0)
    {
        return INDEX_NONE;
    }
    if (Score.Stems[I].bAsPlayed)
    {
        return N < Score.Stems[I].Left.Num() ? N : INDEX_NONE;
    }
    const FLoopFrames& L = Loops[I];
    int64 P = int64(L.Start) + N;
    if (P >= L.LoopEnd)
    {
        const int64 Length = FMath::Max(1, L.LoopEnd - L.LoopStart);
        P = L.LoopStart + (P - L.LoopStart) % Length;
    }
    return int32(P);
}

double FPlayback::GainAt(int32 I, int32 N) const
{
    N = FMath::Clamp(N, 0, Blocks * BlockFrames - 1);
    const int32 B = N / BlockFrames, M = N % BlockFrames;
    const double Prev = B > 0 ? Predicted[I][B - 1] : Predicted[I][0];
    return Prev + (Predicted[I][FMath::Min(B, Blocks - 1)] - Prev) * double(M) / BlockFrames;
}

namespace
{
// The energy of a target the stems in Use explain by least squares: g.b at the normal equations' solution (Rhs is the
// target against every active stem, Aa their Gram matrix).
double Explained(const TArray<double>& Aa, int32 Na, const TArray<int32>& Use, const TArray<double>& Rhs)
{
    const int32 M = Use.Num();
    TArray<double> Sub, B, G;
    Sub.SetNumUninitialized(M * M);
    B.SetNumUninitialized(M);
    for (int32 I = 0; I < M; ++I)
    {
        B[I] = Rhs[Use[I]];
        for (int32 J = 0; J < M; ++J)
        {
            Sub[I * M + J] = Aa[Use[I] * Na + Use[J]];
        }
    }
    double Sum = 0.0;
    if (M > 0 && Solve(Sub, B, M, G))
    {
        for (int32 I = 0; I < M; ++I)
        {
            Sum += G[I] * B[I];
        }
    }
    return Sum;
}

// The stems that span a window's mix, in order: one whose signal the earlier ones already make there (two stems that
// play the same audio) adds nothing to the fit and is left out, so the residual stays the mix's own.
TArray<int32> Spanning(const TArray<double>& Aa, int32 Na)
{
    TArray<int32> Kept;
    TArray<double> Column;
    Column.SetNumUninitialized(Na);
    for (int32 I = 0; I < Na; ++I)
    {
        for (int32 J = 0; J < Na; ++J)
        {
            Column[J] = Aa[J * Na + I];
        }
        const double Own = Aa[I * Na + I], Left = Own - Explained(Aa, Na, Kept, Column);
        if (Left > 1e-9 * Own && Left > 1e-12)
        {
            Kept.Add(I);
        }
    }
    return Kept;
}
} // namespace

FGainRead ReadGains(const FPlayback& Play)
{
    FGainRead Out;
    const int32 K = Play.K, Blocks = Play.Blocks, BlockFrames = Play.BlockFrames, PerWindow = Out.PerWindow;
    // Gains window by window (four blocks each), by least squares over both channels, against what the same least
    // squares reads from the model's own mix (a gain ramping inside a window reads as its stem-energy weighted mean,
    // not its plain mean); each read is weighed by its precision.
    const int32 Windows = Blocks / PerWindow;
    Out.Windows = FMath::Max(0, Windows - 1); // the first window, before the latency is known, is not read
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
        const TArray<int32> Kept = Spanning(Aa, Na);
        if (Na > 0 && Kept.Num() < Na)
        {
            // Stems that play one signal here: the mix is fitted on the stems that span it, and no gain is read in
            // this window, since any split of the shared signal between them fits as well.
            ++Out.Aliased;
            ResidualEnergy += FMath::Max(0.0, WindowEnergy - Explained(Aa, Na, Kept, Ba));
            continue;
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
    Out.bMeasured = SumW > 0.0;
    Out.Rms = Out.bMeasured ? FMath::Sqrt(SumSq / SumW) : 1.0;
    Out.Worst = WorstGain;
    Out.WorstStem = WorstStem;
    Out.WorstAtS = WorstAt;
    return Out;
}
} // namespace McpMusicCheck
