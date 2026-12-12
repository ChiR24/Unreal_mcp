// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/Music/McpBeatParts.h"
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
} // namespace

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

double Vertex(double A, double B, double C)
{
    const double Den = A - 2.0 * B + C;
    return FMath::Abs(Den) > 1e-300 ? FMath::Clamp(0.5 * (A - C) / Den, -0.5, 0.5) : 0.0;
}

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
} // namespace McpBeatTrack
