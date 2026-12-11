// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpBeatParts.h"

namespace McpBeatTrack
{
namespace
{
// The global tempo: TPS(tau) = W(tau) sum O(t) O(t - tau), W a Gaussian in log2 lag; the period in frames (0: none),
// and whether the triple meter's TPS3 won over TPS2.
double GlobalPeriod(const TArray<double>& Onset, double FrameRate, const FOptions& Options, bool& bOutTriple)
{
    const int32 T = Onset.Num();
    const int32 MaxLag = FMath::Min(T - 1, FMath::RoundToInt(4.0 * FrameRate));
    TArray<double> Tps;
    Tps.Init(0.0, MaxLag + 1);
    const double Centre = Options.PriorBeatS * FrameRate;
    for (int32 Lag = 1; Lag <= MaxLag; ++Lag)
    {
        double Acc = 0.0;
        for (int32 N = Lag; N < T; ++N)
        {
            Acc += Onset[N] * Onset[N - Lag];
        }
        Tps[Lag] = Acc * FMath::Exp(-0.5 * FMath::Square(FMath::Log2(Lag / Centre) / Options.PriorOctaves));
    }
    auto At = [&](int32 Lag) { return Lag >= 1 && Lag <= MaxLag ? Tps[Lag] : 0.0; };
    double Best2 = -1e300, Best3 = -1e300;
    int32 Lag2 = 0, Lag3 = 0;
    const int32 MinLag = FMath::Max(2, FMath::RoundToInt(0.2 * FrameRate));
    for (int32 Lag = MinLag; 3 * Lag + 1 <= MaxLag; ++Lag)
    {
        const double Two = At(Lag) + 0.5 * At(2 * Lag) + 0.25 * At(2 * Lag - 1) + 0.25 * At(2 * Lag + 1);
        const double Three = At(Lag) + 0.33 * At(3 * Lag) + 0.33 * At(3 * Lag - 1) + 0.33 * At(3 * Lag + 1);
        if (Two > Best2)
        {
            Best2 = Two;
            Lag2 = Lag;
        }
        if (Three > Best3)
        {
            Best3 = Three;
            Lag3 = Lag;
        }
    }
    if (Lag2 == 0 && Lag3 == 0)
    {
        return 0.0;
    }
    bOutTriple = Best3 > Best2;
    const int32 Lag = bOutTriple ? Lag3 : Lag2;
    return Lag + Vertex(At(Lag - 1), At(Lag), At(Lag + 1));
}

// The dynamic program on the local score (the envelope smoothed by a Gaussian of a 32nd of the period, as Ellis's
// reference implementation does): the beat frames, without the padding beats in silence at either end.
TArray<int32> DynamicBeats(const TArray<double>& Onset, double Period, const FOptions& Options, TArray<double>& OutLocal)
{
    const int32 T = Onset.Num();
    OutLocal = Smooth(Onset, FMath::Max(0.5, Period / 32.0));
    const TArray<double>& Local = OutLocal;
    TArray<double> Score;
    TArray<int32> Back;
    Score.SetNumUninitialized(T);
    Back.Init(INDEX_NONE, T);
    const int32 Earliest = FMath::RoundToInt(2.0 * Period), Latest = FMath::Max(1, FMath::RoundToInt(0.5 * Period));
    for (int32 N = 0; N < T; ++N)
    {
        double Best = -1e300;
        int32 From = INDEX_NONE;
        for (int32 Prev = FMath::Max(0, N - Earliest); Prev <= N - Latest; ++Prev)
        {
            const double Value = Score[Prev] - Options.Tightness * FMath::Square(FMath::Loge((N - Prev) / Period));
            if (Value > Best)
            {
                Best = Value;
                From = Prev;
            }
        }
        Score[N] = Local[N] + (From != INDEX_NONE ? Best : 0.0);
        Back[N] = From;
    }
    int32 Last = T - 1;
    for (int32 N = FMath::Max(0, T - FMath::RoundToInt(Period)); N < T; ++N)
    {
        if (Score[N] > Score[Last])
        {
            Last = N;
        }
    }
    TArray<int32> Frames;
    for (int32 N = Last; N != INDEX_NONE; N = Back[N])
    {
        Frames.Insert(N, 0);
    }
    // Beats in silence at either end (local score under half the beats' RMS) are the program's padding, not beats.
    double Sum = 0.0;
    for (const int32 F : Frames)
    {
        Sum += FMath::Square(Local[F]);
    }
    const double Floor = 0.5 * FMath::Sqrt(Sum / FMath::Max(1, Frames.Num()));
    while (Frames.Num() > 2 && Local[Frames[0]] < Floor)
    {
        Frames.RemoveAt(0);
    }
    while (Frames.Num() > 2 && Local[Frames.Last()] < Floor)
    {
        Frames.Pop();
    }
    return Frames;
}

// Beat k at A + k P, by least squares (k counted in periods, so a skipped beat keeps its place); one refit without the
// beats more than a fifth of a period off the line.
FGrid FitGrid(const TArray<int32>& Frames, double Period, double FrameRate)
{
    FGrid G;
    for (const int32 F : Frames)
    {
        // Two detections that round to one beat index (closer than half a period) are one beat: the first is kept, so
        // each index is fitted to one detection.
        const double K = FMath::RoundToDouble((F - Frames[0]) / Period);
        if (G.K.Num() > 0 && K <= G.K.Last())
        {
            continue;
        }
        G.K.Add(K);
        G.Y.Add(F / FrameRate);
    }
    G.P = Period / FrameRate;
    G.Use.Init(true, G.K.Num());
    for (int32 Round = 0; Round < 2; ++Round)
    {
        double Sk = 0.0, Sy = 0.0, Skk = 0.0, Sky = 0.0, Count = 0.0;
        for (int32 I = 0; I < G.K.Num(); ++I)
        {
            if (G.Use[I])
            {
                Sk += G.K[I];
                Sy += G.Y[I];
                Skk += G.K[I] * G.K[I];
                Sky += G.K[I] * G.Y[I];
                Count += 1.0;
            }
        }
        const double Den = Count * Skk - Sk * Sk;
        if (Count < 3 || FMath::Abs(Den) < 1e-300)
        {
            break;
        }
        G.P = (Count * Sky - Sk * Sy) / Den;
        G.A = (Sy - G.P * Sk) / Count;
        for (int32 I = 0; I < G.K.Num(); ++I)
        {
            G.Use[I] = FMath::Abs(G.Y[I] - (G.A + G.P * G.K[I])) <= 0.2 * G.P;
        }
    }
    return G;
}

// The grid's phase on the attacks themselves, to a sample: near each beat, where the energy of the next 5 ms most
// exceeds that of the 5 ms before; the median offset of the clear attacks (a rise of 6 dB or more) moves the line.
double AttackOffset(const TArray<float>& Mono, double SampleRate, const FGrid& G)
{
    TArray<double> Prefix;
    Prefix.SetNumUninitialized(Mono.Num() + 1);
    Prefix[0] = 0.0;
    for (int32 N = 0; N < Mono.Num(); ++N)
    {
        Prefix[N + 1] = Prefix[N] + double(Mono[N]) * Mono[N];
    }
    const int32 W = FMath::Max(8, FMath::RoundToInt(0.005 * SampleRate)), Reach = FMath::RoundToInt(0.03 * SampleRate);
    TArray<double> Offsets;
    for (int32 I = 0; I < G.K.Num(); ++I)
    {
        const int32 Centre = FMath::RoundToInt((G.A + G.P * G.K[I]) * SampleRate);
        double Best = 0.0;
        int32 At = INDEX_NONE;
        for (int32 N = FMath::Max(W, Centre - Reach); N <= FMath::Min(Mono.Num() - W, Centre + Reach); ++N)
        {
            const double After = Prefix[N + W] - Prefix[N], Before = Prefix[N] - Prefix[N - W];
            const double Rise = FMath::Loge((After + 1e-12) / (Before + 1e-12));
            if (Rise > Best)
            {
                Best = Rise;
                At = N;
            }
        }
        if (At != INDEX_NONE && Best >= FMath::Loge(4.0))
        {
            Offsets.Add(At / SampleRate - (G.A + G.P * G.K[I]));
        }
    }
    if (Offsets.Num() < 3)
    {
        return 0.0;
    }
    Offsets.Sort();
    return Offsets[Offsets.Num() / 2];
}
} // namespace

FBeats Track(const TArray<float>& Mono, double SampleRate, const FOptions& Options)
{
    FBeats Out;
    double FrameRate = 250.0;
    TArray<double> Low, Mel;
    const TArray<double> Onset = OnsetStrength(Mono, SampleRate, FrameRate, &Low, &Mel);
    Out.FrameRate = FrameRate;
    if (Onset.Num() < FMath::RoundToInt(4.0 * FrameRate))
    {
        return Out; // under four seconds: too short for a tempo
    }
    if (!Onset.ContainsByPredicate([](double Value) { return Value != 0.0; }))
    {
        return Out; // silence: no onset to find a beat in, whatever period the prior would pick
    }
    const double Period = Options.KnownBpm > 0.0 ? FrameRate * 60.0 / Options.KnownBpm : GlobalPeriod(Onset, FrameRate, Options, Out.bTriple);
    if (Period <= 0.0)
    {
        return Out;
    }
    Out.TempoBpm = 60.0 * FrameRate / Period;
    TArray<double> Local;
    const TArray<int32> Frames = DynamicBeats(Onset, Period, Options, Local);
    if (Frames.Num() < 4)
    {
        return Out;
    }
    FGrid Grid = FitGrid(Frames, Period, FrameRate);
    Grid.A += AttackOffset(Mono, SampleRate, Grid);
    double Jitter = 0.0;
    int32 Used = 0;
    for (int32 I = 0; I < Grid.K.Num(); ++I)
    {
        if (Grid.Use[I])
        {
            Jitter += FMath::Square(Grid.Y[I] - (Grid.A + Grid.P * Grid.K[I]));
            ++Used;
        }
    }
    Out.JitterS = FMath::Sqrt(Jitter / FMath::Max(1, Used));
    Out.PeriodS = Grid.P;
    Out.Bpm = 60.0 / Grid.P;
    Out.FirstBeatS = Grid.A;
    for (const double Each : Grid.K)
    {
        Out.Beats.Add(Grid.A + Grid.P * Each);
    }
    Downbeats(Mel, Low, FrameRate, Grid, Options, Out);
    Out.bValid = true;
    return Out;
}
} // namespace McpBeatTrack
