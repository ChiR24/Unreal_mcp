// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AudioAuthoring/McpLoudness.h"

namespace McpLoudness
{
namespace
{
constexpr double LoudnessAbsoluteGate = -70.0;
constexpr double LoudnessRelativeGate = -10.0;

struct FLoudnessFilter
{
    double B[5] = {};
    double A[5] = {};
};

// The K-weighting filter for a sample rate: libebur128's analogue prototypes (a +4 dB shelf above 1.68 kHz, a high pass
// at 38 Hz) through the bilinear transform, the two sections multiplied into one.
FLoudnessFilter LoudnessFilterFor(double Rate)
{
    double F0 = 1681.974450955533, Q = 0.7071752369554196;
    double K = FMath::Tan(DOUBLE_PI * F0 / Rate);
    const double Vh = FMath::Pow(10.0, 3.999843853973347 / 20.0), Vb = FMath::Pow(Vh, 0.4996667741545416);
    const double A0 = 1.0 + K / Q + K * K;
    const double Pb[3] = {(Vh + Vb * K / Q + K * K) / A0, 2.0 * (K * K - Vh) / A0, (Vh - Vb * K / Q + K * K) / A0};
    const double Pa[3] = {1.0, 2.0 * (K * K - 1.0) / A0, (1.0 - K / Q + K * K) / A0};
    F0 = 38.13547087602444;
    Q = 0.5003270373238773;
    K = FMath::Tan(DOUBLE_PI * F0 / Rate);
    const double Rb[3] = {1.0, -2.0, 1.0};
    const double Ra[3] = {1.0, 2.0 * (K * K - 1.0) / (1.0 + K / Q + K * K), (1.0 - K / Q + K * K) / (1.0 + K / Q + K * K)};
    FLoudnessFilter Out;
    for (int32 I = 0; I < 3; ++I)
    {
        for (int32 J = 0; J < 3; ++J)
        {
            Out.B[I + J] += Pb[I] * Rb[J];
            Out.A[I + J] += Pa[I] * Ra[J];
        }
    }
    return Out;
}

double LoudnessWeight(int32 Channel, int32 Channels)
{
    return Channels < 6 ? 1.0 : Channel == 3 ? 0.0 : Channel >= 4 ? 1.41 : 1.0;
}

double LoudnessOf(double MeanSquare)
{
    return -0.691 + 10.0 * FMath::LogX(10.0, MeanSquare);
}

// The loudness of the mean of the blocks whose own loudness is above Gate; unset when none is.
TOptional<double> LoudnessAbove(const TArray<double>& Blocks, double Gate)
{
    double Sum = 0.0;
    int32 Count = 0;
    for (const double Block : Blocks)
    {
        if (Block > 0.0 && LoudnessOf(Block) > Gate)
        {
            Sum += Block;
            ++Count;
        }
    }
    return Count > 0 ? TOptional<double>(LoudnessOf(Sum / Count)) : TOptional<double>();
}

// K-weighted energy per 100 ms hop, summed over the weighted channels; empty under one hop.
TArray<double> HopEnergies(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate, int32& OutHop)
{
    const int32 Hop = FMath::RoundToInt(SampleRate * 0.1);
    OutHop = Hop;
    const int32 Hops = Channels > 0 && Hop > 0 ? Interleaved.Num() / Channels / Hop : 0;
    TArray<double> HopEnergy;
    HopEnergy.Init(0.0, Hops);
    if (Hops == 0)
    {
        return HopEnergy;
    }
    const FLoudnessFilter Filter = LoudnessFilterFor(SampleRate);
    for (int32 Channel = 0; Channel < Channels; ++Channel)
    {
        const double Weight = LoudnessWeight(Channel, Channels);
        double V[5] = {};
        for (int32 Frame = 0; Weight > 0.0 && Frame < Hops * Hop; ++Frame)
        {
            const double V0 = Interleaved[Frame * Channels + Channel] - Filter.A[1] * V[1] - Filter.A[2] * V[2] - Filter.A[3] * V[3] - Filter.A[4] * V[4];
            const double Y = Filter.B[0] * V0 + Filter.B[1] * V[1] + Filter.B[2] * V[2] + Filter.B[3] * V[3] + Filter.B[4] * V[4];
            V[4] = V[3];
            V[3] = V[2];
            V[2] = V[1];
            V[1] = V0;
            HopEnergy[Frame / Hop] += Weight * Y * Y;
        }
    }
    return HopEnergy;
}

// Mean square of windows of Width hops, one hop apart.
TArray<double> Windows(const TArray<double>& HopEnergy, int32 Width, int32 Hop)
{
    TArray<double> Out;
    double Sum = 0.0;
    for (int32 At = 0; At < HopEnergy.Num(); ++At)
    {
        Sum += HopEnergy[At] - (At >= Width ? HopEnergy[At - Width] : 0.0);
        if (At >= Width - 1)
        {
            Out.Add(FMath::Max(0.0, Sum) / (double(Width) * Hop));
        }
    }
    return Out;
}
} // namespace

TOptional<double> Integrated(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate)
{
    // The energies in a statement of their own: that call sets Hop, and a compiler may evaluate a call's arguments in
    // any order (MSVC read Hop, still 0, before the call that sets it, and every measure came back unset).
    int32 Hop = 0;
    const TArray<double> Energy = HopEnergies(Interleaved, Channels, SampleRate, Hop);
    const TArray<double> Blocks = Windows(Energy, 4, Hop); // 400 ms, 75% overlap
    const TOptional<double> Ungated = LoudnessAbove(Blocks, LoudnessAbsoluteGate);
    return Ungated.IsSet() ? LoudnessAbove(Blocks, FMath::Max(LoudnessAbsoluteGate, Ungated.GetValue() + LoudnessRelativeGate)) : Ungated;
}

TOptional<double> Range(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate)
{
    int32 Hop = 0;
    const TArray<double> Energy = HopEnergies(Interleaved, Channels, SampleRate, Hop); // before Hop is read, as above
    const TArray<double> ShortTerm = Windows(Energy, 30, Hop); // 3 s every 100 ms
    const TOptional<double> Ungated = LoudnessAbove(ShortTerm, LoudnessAbsoluteGate);
    if (!Ungated.IsSet())
    {
        return TOptional<double>();
    }
    const double Gate = FMath::Max(LoudnessAbsoluteGate, Ungated.GetValue() - 20.0);
    TArray<double> Kept;
    for (const double Window : ShortTerm)
    {
        if (Window > 0.0 && LoudnessOf(Window) > Gate)
        {
            Kept.Add(LoudnessOf(Window));
        }
    }
    if (Kept.Num() < 2)
    {
        return TOptional<double>(0.0);
    }
    Kept.Sort();
    auto At = [&Kept](double Share) { return Kept[FMath::Clamp(FMath::RoundToInt((Kept.Num() - 1) * Share), 0, Kept.Num() - 1)]; };
    return TOptional<double>(At(0.95) - At(0.10));
}

double TruePeak(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate)
{
    // libebur128's interpolator: a 49-tap Hann-windowed sinc, oversampling 4x under 96 kHz and 2x under 192 kHz.
    const int32 Factor = SampleRate < 96000 ? 4 : SampleRate < 192000 ? 2 : 1;
    double Peak = 0.0;
    if (Channels <= 0)
    {
        return Peak;
    }
    const int32 Frames = Interleaved.Num() / Channels;
    if (Factor == 1)
    {
        for (const float Sample : Interleaved)
        {
            Peak = FMath::Max(Peak, double(FMath::Abs(Sample)));
        }
        return Peak;
    }
    constexpr int32 Taps = 49;
    TArray<double> H;
    H.SetNumUninitialized(Taps);
    for (int32 J = 0; J < Taps; ++J)
    {
        const double M = J - (Taps - 1) / 2.0;
        const double X = M * DOUBLE_PI / Factor;
        H[J] = (FMath::Abs(M) > 1e-9 ? FMath::Sin(X) / X : 1.0) * 0.5 * (1.0 - FMath::Cos(2.0 * DOUBLE_PI * J / (Taps - 1)));
    }
    for (int32 Channel = 0; Channel < Channels; ++Channel)
    {
        for (int32 Frame = 0; Frame < Frames; ++Frame)
        {
            for (int32 Phase = 0; Phase < Factor; ++Phase)
            {
                double Y = 0.0;
                for (int32 Tap = Phase, Back = 0; Tap < Taps; Tap += Factor, ++Back)
                {
                    Y += Frame >= Back ? H[Tap] * Interleaved[(Frame - Back) * Channels + Channel] : 0.0;
                }
                Peak = FMath::Max(Peak, FMath::Abs(Y));
            }
        }
    }
    return Peak;
}

int32 ClippedRuns(const TArray<float>& Interleaved, int32 Channels, int32 MinRun)
{
    int32 Runs = 0;
    for (int32 Channel = 0; Channels > 0 && Channel < Channels; ++Channel)
    {
        int32 Run = 0;
        for (int32 At = Channel; At < Interleaved.Num(); At += Channels)
        {
            Run = FMath::Abs(Interleaved[At]) >= 0.999f ? Run + 1 : 0;
            Runs += Run == MinRun ? 1 : 0;
        }
    }
    return Runs;
}
} // namespace McpLoudness
