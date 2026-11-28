// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/McpAudioFft.h"

namespace McpBeatTrack
{
namespace
{
double HzToMel(double Hz)
{
    return 2595.0 * FMath::LogX(10.0, 1.0 + Hz / 700.0);
}

double MelToHz(double Mel)
{
    return 700.0 * (FMath::Pow(10.0, Mel / 2595.0) - 1.0);
}

// Gaussian smoothing of a frame series (zero outside), Sigma in frames.
TArray<double> Smooth(const TArray<double>& In, double Sigma)
{
    const int32 Half = FMath::Max(1, FMath::CeilToInt(3.0 * Sigma));
    TArray<double> Kernel;
    Kernel.SetNumUninitialized(2 * Half + 1);
    double Sum = 0.0;
    for (int32 K = -Half; K <= Half; ++K)
    {
        Kernel[K + Half] = FMath::Exp(-0.5 * FMath::Square(K / Sigma));
        Sum += Kernel[K + Half];
    }
    TArray<double> Out;
    Out.Init(0.0, In.Num());
    for (int32 N = 0; N < In.Num(); ++N)
    {
        double Acc = 0.0;
        for (int32 K = -Half; K <= Half; ++K)
        {
            const int32 M = N + K;
            if (M >= 0 && M < In.Num())
            {
                Acc += Kernel[K + Half] * In[M];
            }
        }
        Out[N] = Acc / Sum;
    }
    return Out;
}

// Parabolic vertex of three neighbours, as an offset in [-0.5, 0.5].
double Vertex(double A, double B, double C)
{
    const double Den = A - 2.0 * B + C;
    return FMath::Abs(Den) > 1e-300 ? FMath::Clamp(0.5 * (A - C) / Den, -0.5, 0.5) : 0.0;
}
} // namespace

TArray<double> OnsetStrength(const TArray<float>& Mono, double SampleRate, double& OutFrameRate, TArray<double>* OutLowBand, TArray<double>* OutMel)
{
    const int32 Hop = FMath::Max(1, FMath::RoundToInt(0.004 * SampleRate));
    const int32 Window = FMath::Max(16, FMath::RoundToInt(0.032 * SampleRate));
    const int32 Size = McpAudioFft::SizeFor(Window);
    OutFrameRate = SampleRate / Hop;
    const int32 Frames = Mono.Num() / Hop + 1;
    TArray<double> Onset, Low;
    Onset.Init(0.0, Frames);
    Low.Init(0.0, Frames);
    if (Mono.Num() < Window)
    {
        if (OutLowBand)
        {
            *OutLowBand = Low;
        }
        if (OutMel)
        {
            OutMel->Init(0.0, Frames * MelBands);
        }
        return Onset;
    }

    // 40 triangular Mel bands from 0 to 4 kHz on the STFT's bins; bands whose centre is under 200 Hz are the low band.
    constexpr int32 Bands = MelBands;
    const double TopHz = FMath::Min(4000.0, 0.5 * SampleRate);
    const double TopMel = HzToMel(TopHz);
    TArray<double> Edges;
    for (int32 B = 0; B < Bands + 2; ++B)
    {
        Edges.Add(MelToHz(TopMel * B / (Bands + 1)));
    }
    struct FTap
    {
        int32 Band, Bin;
        double Weight;
    };
    TArray<FTap> Taps;
    int32 LowBands = 0;
    for (int32 B = 0; B < Bands; ++B)
    {
        if (Edges[B + 1] < 200.0)
        {
            LowBands = B + 1;
        }
        for (int32 K = 1; K < Size / 2; ++K)
        {
            const double Hz = K * SampleRate / Size;
            double W = 0.0;
            if (Hz > Edges[B] && Hz <= Edges[B + 1])
            {
                W = (Hz - Edges[B]) / (Edges[B + 1] - Edges[B]);
            }
            else if (Hz > Edges[B + 1] && Hz < Edges[B + 2])
            {
                W = (Edges[B + 2] - Hz) / (Edges[B + 2] - Edges[B + 1]);
            }
            if (W > 0.0)
            {
                Taps.Add({B, K, W});
            }
        }
    }
    LowBands = FMath::Max(LowBands, 2);
    TArray<double> Hann;
    Hann.SetNumUninitialized(Window);
    for (int32 N = 0; N < Window; ++N)
    {
        Hann[N] = 0.5 * (1.0 - FMath::Cos(2.0 * PI * N / Window));
    }

    // Two frames ride in one complex transform (one as the real part, one as the imaginary).
    TArray<double> MelDb;
    MelDb.Init(0.0, Frames * Bands);
    TArray<double> Re, Im, Mag0, Mag1;
    Mag0.SetNumUninitialized(Size / 2);
    Mag1.SetNumUninitialized(Size / 2);
    for (int32 F = 0; F < Frames; F += 2)
    {
        Re.Init(0.0, Size);
        Im.Init(0.0, Size);
        for (int32 Pair = 0; Pair < 2 && F + Pair < Frames; ++Pair)
        {
            TArray<double>& Into = Pair == 0 ? Re : Im;
            const int32 Start = (F + Pair) * Hop - Window / 2; // the frame centred on its time
            for (int32 N = 0; N < Window; ++N)
            {
                const int32 S = Start + N;
                Into[N] = S >= 0 && S < Mono.Num() ? Mono[S] * Hann[N] : 0.0;
            }
        }
        McpAudioFft::Transform(Re, Im, false);
        for (int32 K = 0; K < Size / 2; ++K)
        {
            const int32 J = (Size - K) % Size;
            const double ARe = 0.5 * (Re[K] + Re[J]), AIm = 0.5 * (Im[K] - Im[J]);
            const double BRe = 0.5 * (Im[K] + Im[J]), BIm = -0.5 * (Re[K] - Re[J]);
            Mag0[K] = FMath::Sqrt(ARe * ARe + AIm * AIm);
            Mag1[K] = FMath::Sqrt(BRe * BRe + BIm * BIm);
        }
        for (int32 Pair = 0; Pair < 2 && F + Pair < Frames; ++Pair)
        {
            const TArray<double>& Mag = Pair == 0 ? Mag0 : Mag1;
            double* Row = &MelDb[(F + Pair) * Bands];
            for (const FTap& Tap : Taps)
            {
                Row[Tap.Band] += Tap.Weight * Mag[Tap.Bin];
            }
        }
    }
    double Loudest = -1e300;
    for (double& Value : MelDb)
    {
        Value = 20.0 * FMath::LogX(10.0, FMath::Max(Value, 1e-10));
        Loudest = FMath::Max(Loudest, Value);
    }
    for (double& Value : MelDb)
    {
        Value = FMath::Max(Value, Loudest - 80.0);
    }
    if (OutMel)
    {
        *OutMel = MelDb;
    }
    for (int32 F = 1; F < Frames; ++F)
    {
        for (int32 B = 0; B < Bands; ++B)
        {
            const double Rise = FMath::Max(0.0, MelDb[F * Bands + B] - MelDb[(F - 1) * Bands + B]);
            Onset[F] += Rise;
            if (B < LowBands)
            {
                Low[F] += Rise;
            }
        }
    }
    // High pass near 0.4 Hz ([1 -1] / [1 -0.99] at 250 frames a second), a 20 ms Gaussian (full width at half
    // maximum), unit standard deviation.
    const double Pole = FMath::Exp(-2.0 * PI * 0.4 / OutFrameRate);
    for (TArray<double>* Series : {&Onset, &Low})
    {
        TArray<double>& S = *Series;
        double Previous = 0.0, Out = 0.0;
        for (int32 F = 0; F < Frames; ++F)
        {
            Out = S[F] - Previous + Pole * Out;
            Previous = S[F];
            S[F] = Out;
        }
        S = Smooth(S, 0.020 * OutFrameRate / 2.3548);
        double Mean = 0.0, Var = 0.0;
        for (const double V : S)
        {
            Mean += V;
        }
        Mean /= FMath::Max(1, Frames);
        for (const double V : S)
        {
            Var += FMath::Square(V - Mean);
        }
        const double Sd = FMath::Sqrt(Var / FMath::Max(1, Frames));
        for (double& V : S)
        {
            V = Sd > 1e-300 ? V / Sd : 0.0;
        }
    }
    if (OutLowBand)
    {
        *OutLowBand = MoveTemp(Low);
    }
    return Onset;
}

FBeats Track(const TArray<float>& Mono, double SampleRate, const FOptions& Options)
{
    FBeats Out;
    double FrameRate = 250.0;
    TArray<double> Low, Mel;
    const TArray<double> Onset = OnsetStrength(Mono, SampleRate, FrameRate, &Low, &Mel);
    Out.FrameRate = FrameRate;
    const int32 T = Onset.Num();
    if (T < FMath::RoundToInt(4.0 * FrameRate))
    {
        return Out; // under four seconds: too short for a tempo
    }

    // The global tempo: TPS(tau) = W(tau) sum O(t) O(t - tau), W a Gaussian in log2 lag.
    double Period = 0.0; // frames
    if (Options.KnownBpm > 0.0)
    {
        Period = FrameRate * 60.0 / Options.KnownBpm;
    }
    else
    {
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
            return Out;
        }
        Out.bTriple = Best3 > Best2;
        const int32 Lag = Out.bTriple ? Lag3 : Lag2;
        Period = Lag + Vertex(At(Lag - 1), At(Lag), At(Lag + 1));
    }
    Out.TempoBpm = 60.0 * FrameRate / Period;

    // The dynamic program on the local score (the envelope smoothed by a Gaussian of a 32nd of the period, as Ellis's
    // reference implementation does).
    const TArray<double> Local = Smooth(Onset, FMath::Max(0.5, Period / 32.0));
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
    {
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
    }
    if (Frames.Num() < 4)
    {
        return Out;
    }

    // Beat k at A + k P, by least squares (k counted in periods, so a skipped beat keeps its place); one refit without
    // the beats more than a fifth of a period off the line.
    TArray<double> K, Y;
    for (const int32 F : Frames)
    {
        K.Add(FMath::RoundToDouble((F - Frames[0]) / Period));
        Y.Add(F / FrameRate);
    }
    double A = 0.0, P = Period / FrameRate;
    TArray<bool> Use;
    Use.Init(true, K.Num());
    for (int32 Round = 0; Round < 2; ++Round)
    {
        double Sk = 0.0, Sy = 0.0, Skk = 0.0, Sky = 0.0, Count = 0.0;
        for (int32 I = 0; I < K.Num(); ++I)
        {
            if (Use[I])
            {
                Sk += K[I];
                Sy += Y[I];
                Skk += K[I] * K[I];
                Sky += K[I] * Y[I];
                Count += 1.0;
            }
        }
        const double Den = Count * Skk - Sk * Sk;
        if (Count < 3 || FMath::Abs(Den) < 1e-300)
        {
            break;
        }
        P = (Count * Sky - Sk * Sy) / Den;
        A = (Sy - P * Sk) / Count;
        for (int32 I = 0; I < K.Num(); ++I)
        {
            Use[I] = FMath::Abs(Y[I] - (A + P * K[I])) <= 0.2 * P;
        }
    }

    // The grid's phase on the attacks themselves, to a sample: near each beat, where the energy of the next 5 ms most
    // exceeds that of the 5 ms before; the median offset of the clear attacks (a rise of 6 dB or more) moves the line.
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
        for (int32 I = 0; I < K.Num(); ++I)
        {
            const int32 Centre = FMath::RoundToInt((A + P * K[I]) * SampleRate);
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
                Offsets.Add(At / SampleRate - (A + P * K[I]));
            }
        }
        if (Offsets.Num() >= 3)
        {
            Offsets.Sort();
            A += Offsets[Offsets.Num() / 2];
        }
    }
    double Jitter = 0.0;
    int32 Used = 0;
    for (int32 I = 0; I < K.Num(); ++I)
    {
        if (Use[I])
        {
            Jitter += FMath::Square(Y[I] - (A + P * K[I]));
            ++Used;
        }
    }
    Out.JitterS = FMath::Sqrt(Jitter / FMath::Max(1, Used));
    Out.PeriodS = P;
    Out.Bpm = 60.0 / P;
    Out.FirstBeatS = A;
    for (const double Each : K)
    {
        Out.Beats.Add(A + P * Each);
    }

    // The bar's first beat (Davies and Plumbley 2006, "A spectral difference approach to downbeat extraction"): the
    // spectrum averaged over each beat changes most from the beat before at the bar line, where chords and bass move;
    // the beat phase with the largest mean symmetric Kullback-Leibler divergence there wins, here with the low-frequency
    // onset at the beats (the kick's accent) added, each scaled by its mean over the phases.
    const int32 PerBar = FMath::Max(1, Options.BeatsPerBar);
    TArray<double> Change, Accent, Count;
    Change.Init(0.0, PerBar);
    Accent.Init(0.0, PerBar);
    Count.Init(0.0, PerBar);
    TArray<double> Previous;
    for (int32 I = 0; I < K.Num(); ++I)
    {
        const int32 From = FMath::Clamp(FMath::RoundToInt((A + P * K[I]) * FrameRate), 0, T - 1);
        const int32 To = FMath::Clamp(FMath::RoundToInt((A + P * (K[I] + 1.0)) * FrameRate), From + 1, T);
        TArray<double> Spectrum;
        Spectrum.Init(1e-9, MelBands);
        double Total = 0.0;
        for (int32 F = From; F < To; ++F)
        {
            for (int32 B = 0; B < MelBands; ++B)
            {
                const double Magnitude = FMath::Pow(10.0, Mel[F * MelBands + B] / 20.0);
                Spectrum[B] += Magnitude;
                Total += Magnitude;
            }
        }
        for (double& V : Spectrum)
        {
            V /= FMath::Max(Total, 1e-300);
        }
        double Peak = 0.0;
        for (int32 D = -2; D <= 2; ++D)
        {
            if (From + D >= 0 && From + D < T)
            {
                Peak = FMath::Max(Peak, Low[From + D]);
            }
        }
        const int32 Phase = int32(K[I]) % PerBar;
        // A skipped beat leaves no previous spectrum to compare with.
        if (Previous.Num() == MelBands && I > 0 && K[I] - K[I - 1] == 1.0)
        {
            double Divergence = 0.0;
            for (int32 B = 0; B < MelBands; ++B)
            {
                Divergence += (Spectrum[B] - Previous[B]) * FMath::Loge(Spectrum[B] / Previous[B]);
            }
            Change[Phase] += Divergence;
            Accent[Phase] += Peak;
            Count[Phase] += 1.0;
        }
        Previous = MoveTemp(Spectrum);
    }
    double ChangeMean = 0.0, AccentMean = 0.0;
    for (int32 Each = 0; Each < PerBar; ++Each)
    {
        Change[Each] = Count[Each] > 0 ? Change[Each] / Count[Each] : 0.0;
        Accent[Each] = Count[Each] > 0 ? FMath::Max(0.0, Accent[Each] / Count[Each]) : 0.0;
        ChangeMean += Change[Each] / PerBar;
        AccentMean += Accent[Each] / PerBar;
    }
    int32 Phase = 0;
    double Best = -1.0, Second = -1.0;
    for (int32 Each = 0; Each < PerBar; ++Each)
    {
        const double Weight = (ChangeMean > 0.0 ? Change[Each] / ChangeMean : 0.0) + (AccentMean > 0.0 ? Accent[Each] / AccentMean : 0.0);
        if (Weight > Best)
        {
            Second = Best;
            Best = Weight;
            Phase = Each;
        }
        else if (Weight > Second)
        {
            Second = Weight;
        }
    }
    Out.DownbeatPhase = Phase;
    Out.DownbeatContrast = PerBar > 1 && Best > 0.0 ? FMath::Clamp((Best - FMath::Max(Second, 0.0)) / Best, 0.0, 1.0) : 1.0;
    double First = A + P * Phase;
    while (First - PerBar * P >= -0.5 / FrameRate)
    {
        First -= PerBar * P;
    }
    Out.FirstDownbeatS = FMath::Max(0.0, First);
    for (int32 I = 0; I < K.Num(); ++I)
    {
        if ((int32(K[I]) - Phase) % PerBar == 0)
        {
            Out.Downbeats.Add(A + P * K[I]);
        }
    }
    Out.bValid = true;
    return Out;
}
} // namespace McpBeatTrack
