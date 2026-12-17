// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionBands.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"

#include "Domains/Audio/McpAudioFft.h"

namespace McpConvolutionSynth
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;

constexpr double CrossoverOctaves = 1.0 / 6.0;

// The share of the spectrum at Hz above the edge between Edge and Edge + 1 (raised cosine in log frequency).
double Above(int32 Edge, double Hz)
{
    if (Edge < 0)
    {
        return 1.0;
    }
    if (Edge >= Bands - 1)
    {
        return 0.0;
    }
    const double Octaves = FMath::Loge(FMath::Max(Hz, 1e-3) / (McpAcoustic::BandHz[Edge] * FMath::Sqrt(2.0))) / FMath::Loge(2.0);
    const double U = FMath::Clamp((Octaves + CrossoverOctaves) / (2.0 * CrossoverOctaves), 0.0, 1.0);
    return FMath::Square(FMath::Sin(0.5 * PI * U));
}
} // namespace

TArray<float> Masks(int32 Size, double SampleRate, bool bPower)
{
    TArray<float> Out;
    Out.SetNumUninitialized(Bands * Size);
    for (int32 K = 0; K < Size; ++K)
    {
        const double Hz = McpAudioFft::BinHz(K, Size, SampleRate);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            const double Amplitude = FMath::Max(0.0, Above(Band - 1, Hz) - Above(Band, Hz));
            Out[Band * Size + K] = float(bPower ? FMath::Sqrt(Amplitude) : Amplitude);
        }
    }
    return Out;
}

void Stereo(const TArray<float>& Left, const TArray<float>& Right, int32 Size, TArray<double>& Re, TArray<double>& Im)
{
    Re.SetNumZeroed(Size);
    Im.SetNumZeroed(Size);
    for (int32 I = 0; I < FMath::Min(Left.Num(), Size); ++I)
    {
        Re[I] = Left[I];
    }
    for (int32 I = 0; I < FMath::Min(Right.Num(), Size); ++I)
    {
        Im[I] = Right[I];
    }
}

namespace
{
int32 EdgeBin(int32 Sample, int32 Samples, int32 PadEnd, int32 PerBin)
{
    // Past the response: a tail after its end (up to half the padding) goes to the last bin, the wrapped part before
    // its start to the first, so no energy is dropped and none is counted twice.
    const int32 Last = FMath::Max(1, FMath::DivideAndRoundUp(Samples, PerBin)) - 1;
    return Sample < Samples ? Sample / PerBin : Sample < Samples + (PadEnd - Samples) / 2 ? Last : 0;
}
} // namespace

void BandCurves(const TArray<float>& Left, const TArray<float>& Right, double SampleRate, int32 PerBin, TArray<FBands>& OutLeft, TArray<FBands>& OutRight)
{
    const int32 Samples = FMath::Max(Left.Num(), Right.Num());
    const int32 Size = McpAudioFft::SizeFor(Samples + int32(PadSeconds * SampleRate));
    const TArray<float> Power = Masks(Size, SampleRate, true);
    const int32 BinCount = FMath::Max(1, FMath::DivideAndRoundUp(Samples, PerBin)); // only bins that hold samples
    OutLeft.Init(FBands(), BinCount);
    OutRight.Init(FBands(), BinCount);
    TArray<double> Re, Im;
    Stereo(Left, Right, Size, Re, Im);
    McpAudioFft::Transform(Re, Im, false);
    TArray<double> BandRe, BandIm;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        BandRe = Re;
        BandIm = Im;
        double Unit = 0.0; // a unit Dirac's energy in the band (Parseval)
        for (int32 K = 0; K < Size; ++K)
        {
            const double Weight = Power[Band * Size + K];
            BandRe[K] *= Weight;
            BandIm[K] *= Weight;
            Unit += Weight * Weight;
        }
        Unit /= Size;
        McpAudioFft::Transform(BandRe, BandIm, true);
        // Every sample of the transform, the zero-phase tails either side of the response included (EdgeBin), over
        // the same unit: a Dirac anywhere in the response carries exactly one.
        for (int32 I = 0; I < Size && Unit > 0.0; ++I)
        {
            const int32 Bin = EdgeBin(I, Samples, Size, PerBin);
            OutLeft[Bin][Band] += BandRe[I] * BandRe[I] / Unit;
            OutRight[Bin][Band] += BandIm[I] * BandIm[I] / Unit;
        }
    }
}

void BandSmear(TArray<FBands>& Curve, double SampleRate, int32 PerBin)
{
    // The cascade of a synthesis band and its analysis band, M^1.5, as an impulse: its energy per sample, centred.
    const int32 Size = 1 << 15, Half = Size / 2;
    const TArray<float> Mask = Masks(Size, SampleRate, false);
    const int32 Reach = Half / PerBin - 1;
    TArray<double> Kernel[Bands];
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        TArray<double> Re, Im;
        Re.SetNumZeroed(Size);
        Im.SetNumZeroed(Size);
        for (int32 K = 0; K < Size; ++K)
        {
            Re[K] = FMath::Pow(double(Mask[Band * Size + K]), 1.5);
        }
        McpAudioFft::Transform(Re, Im, true);
        Kernel[Band].SetNumZeroed(2 * Reach + 1);
        double Sum = 0.0;
        for (int32 N = -Half; N < Half; ++N)
        {
            const double Sample = Re[(N + Size) % Size], Energy = Sample * Sample;
            // Spread over the bins either side of where it falls, as an arrival anywhere in a bin is.
            const double At = double(N) / PerBin;
            const int32 Low = FMath::FloorToInt32(At);
            const double Blend = At - Low;
            for (const TPair<int32, double>& Part : {TPair<int32, double>(Low, 1.0 - Blend), TPair<int32, double>(Low + 1, Blend)})
            {
                if (Part.Key >= -Reach && Part.Key <= Reach)
                {
                    Kernel[Band][Part.Key + Reach] += Energy * Part.Value;
                    Sum += Energy * Part.Value;
                }
            }
        }
        for (double& Weight : Kernel[Band])
        {
            Weight = Sum > 0.0 ? Weight / Sum : 0.0;
        }
    }
    // Each bin's energy spread by the kernel; what would land before the first bin or after the last stays in it, as
    // BandCurves counts the bands' tails either side of a response (EdgeBin).
    const TArray<FBands> Sharp = Curve;
    for (FBands& Bin : Curve)
    {
        Bin = FBands();
    }
    for (int32 From = 0; From < Sharp.Num(); ++From)
    {
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            for (int32 K = -Reach; K <= Reach && Sharp[From][Band] != 0.0; ++K)
            {
                const double Weight = Kernel[Band][K + Reach];
                if (Weight > 1e-12)
                {
                    Curve[FMath::Clamp(From + K, 0, Sharp.Num() - 1)][Band] += Weight * Sharp[From][Band];
                }
            }
        }
    }
}

TArray<float> DiracSequence(int32 Samples, double SampleRate, double DirectSeconds, double VolumeM3, FRandomStream& Random)
{
    TArray<float> Out;
    Out.SetNumZeroed(Samples);
    double T = 0.0;
    while (true)
    {
        const double Since = T + DirectSeconds;
        const double Density = 4.0 * PI * FMath::Pow(McpAcoustic::SpeedOfSound / 100.0, 3.0) * Since * Since / FMath::Max(VolumeM3, 1.0);
        if (Density >= SampleRate)
        {
            for (int32 I = FMath::FloorToInt32(T * SampleRate); I < Samples; ++I)
            {
                Out[I] = Random.FRand() < 0.5f ? -1.0f : 1.0f;
            }
            return Out;
        }
        T += -FMath::Loge(FMath::Max(double(Random.FRand()), 1e-12)) / FMath::Max(Density, 1.0);
        const int32 At = FMath::RoundToInt32(T * SampleRate);
        if (At >= Samples)
        {
            return Out;
        }
        Out[At] += Random.FRand() < 0.5f ? -1.0f : 1.0f;
    }
}

namespace
{
TArray<double> Smoothed(const TArray<double>& Values)
{
    TArray<double> Sum;
    Sum.SetNumZeroed(Values.Num() + 1);
    for (int32 I = 0; I < Values.Num(); ++I)
    {
        Sum[I + 1] = Sum[I] + Values[I];
    }
    TArray<double> Out;
    Out.SetNumZeroed(Values.Num());
    for (int32 I = 0; I < Values.Num(); ++I)
    {
        const int32 Half = FMath::Max(2, int32(0.05 * I));
        const int32 Low = FMath::Max(0, I - Half), High = FMath::Min(Values.Num(), I + Half + 1);
        Out[I] = (Sum[High] - Sum[Low]) / (High - Low);
    }
    return Out;
}
} // namespace

void Correct(TArray<double>& Gain, const TArray<double>& Target, const TArray<double>& Heard, bool bDecay)
{
    if (bDecay)
    {
        double RestTarget = 0.0, RestHeard = 0.0;
        for (int32 Bin = Gain.Num() - 1; Bin >= 0; --Bin)
        {
            RestTarget += Target[Bin];
            RestHeard += Heard[Bin];
            Gain[Bin] *= RestHeard > 1e-300 ? FMath::Clamp(RestTarget / RestHeard, 0.25, 4.0) : 1.0;
        }
        return;
    }
    const TArray<double> Want = Smoothed(Target), Have = Smoothed(Heard);
    for (int32 Bin = 0; Bin < Gain.Num(); ++Bin)
    {
        const double Ratio = Have[Bin] > 1e-30 ? FMath::Clamp(Want[Bin] / Have[Bin], 0.25, 4.0) : 1.0;
        Gain[Bin] *= FMath::Pow(Ratio, 0.7); // the share of each correction a pass applies
    }
}
} // namespace McpConvolutionSynth

#endif
