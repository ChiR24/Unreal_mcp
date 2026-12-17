// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalSynth.h"

#include "DSP/Filter.h"

namespace McpModalSynth
{
namespace
{
// The band pass's impulse response, measured as the engine runs it. Past its first samples it is a damped sinusoid
// A r^n sin(w n + p), which obeys y[n] = 2 r cos(w) y[n-1] - r^2 y[n-2]: least squares on that recursion gives the pole
// the float filter really has (decay -ln r per sample), and least squares on r^n (a cos w n + b sin w n) its amplitude.
void Ring(double Hz, float Bandwidth, double SampleRate, double ExpectedDecay, double& OutDecay, double& OutAmplitude)
{
    const int32 Length = FMath::Clamp(int32(SampleRate * FMath::Min(2.3 / FMath::Max(ExpectedDecay, 1e-3), 0.25)), 256, int32(SampleRate));
    Audio::FBiquadFilter Filter;
    Filter.Init(float(SampleRate), 1, Audio::EBiquadFilter::Bandpass, float(Hz), Bandwidth, 0.f);
    TArray<float> In, Out;
    In.Init(0.f, Length);
    Out.Init(0.f, Length);
    In[0] = 1.f;
    Filter.ProcessAudio(In.GetData(), Length, Out.GetData());
    double S11 = 0.0, S12 = 0.0, S22 = 0.0, R1 = 0.0, R2 = 0.0;
    for (int32 N = 4; N < Length; ++N)
    {
        const double Y = Out[N], Y1 = Out[N - 1], Y2 = Out[N - 2];
        S11 += Y1 * Y1; S12 += Y1 * Y2; S22 += Y2 * Y2; R1 += Y * Y1; R2 += Y * Y2;
    }
    const double Det = S11 * S22 - S12 * S12;
    const double C1 = (R1 * S22 - R2 * S12) / Det, C2 = (S11 * R2 - S12 * R1) / Det; // y = C1 y1 + C2 y2
    const double R = FMath::Sqrt(FMath::Max(-C2, 1e-300));
    const double W = FMath::Acos(FMath::Clamp(C1 / (2.0 * R), -1.0, 1.0));
    double Scc = 0.0, Scs = 0.0, Sss = 0.0, Ryc = 0.0, Rys = 0.0, Decay = 1.0;
    for (int32 N = 0; N < Length; ++N, Decay *= R)
    {
        const double C = Decay * FMath::Cos(W * N), S = Decay * FMath::Sin(W * N);
        if (N >= 4)
        {
            Scc += C * C; Scs += C * S; Sss += S * S; Ryc += Out[N] * C; Rys += Out[N] * S;
        }
    }
    const double D2 = Scc * Sss - Scs * Scs;
    const double A = (Ryc * Sss - Rys * Scs) / D2, B = (Scc * Rys - Scs * Ryc) / D2;
    OutDecay = -FMath::Loge(R) * SampleRate;
    OutAmplitude = FMath::Sqrt(A * A + B * B);
}
} // namespace

double PulseSpectrum(double Hz, double ContactS, double SampleRate, double DecayPerS)
{
    const int32 Half = FMath::Max(1, FMath::RoundToInt(0.5 * ContactS * SampleRate));
    double Re = 0.0, Im = 0.0;
    for (int32 N = 0; N < 2 * Half; ++N)
    {
        // A sample m of the pulse starts a ring that, read back to the first sample, is r^-m larger.
        const double Value = (N < Half ? double(N) / Half : 1.0 - double(N - Half) / Half) * FMath::Exp(DecayPerS * N / SampleRate);
        Re += Value * FMath::Cos(2.0 * PI * Hz * N / SampleRate);
        Im -= Value * FMath::Sin(2.0 * PI * Hz * N / SampleRate);
    }
    return FMath::Sqrt(Re * Re + Im * Im);
}

bool Calibrate(FBank& Bank, FString* OutError)
{
    Bank.Resonators.Reset();
    for (const FTarget& Target : Bank.Targets)
    {
        FResonator Resonator;
        Resonator.Hz = float(Target.Hz);
        // Decay grows with bandwidth: bisect its logarithm on the filter itself.
        double Low = FMath::Loge(1e-7), High = FMath::Loge(2.0), Decay = 0.0, Amplitude = 0.0;
        for (int32 Step = 0; Step < 48; ++Step)
        {
            const double Mid = 0.5 * (Low + High);
            Ring(Target.Hz, float(FMath::Exp(Mid)), Bank.SampleRate, Target.DecayPerS, Decay, Amplitude);
            if (FMath::Abs(Decay / Target.DecayPerS - 1.0) < 2e-4)
            {
                Low = High = Mid;
                break;
            }
            (Decay < Target.DecayPerS ? Low : High) = Mid;
        }
        Resonator.Bandwidth = float(FMath::Exp(0.5 * (Low + High)));
        Ring(Target.Hz, Resonator.Bandwidth, Bank.SampleRate, Target.DecayPerS, Decay, Amplitude);
        // A decay the float filter cannot reach (a ring too slow or too fast for its bandwidths) is refused, not played
        // at the nearest one it can.
        if (!FMath::IsFinite(Decay) || FMath::Abs(Decay / Target.DecayPerS - 1.0) > 0.05)
        {
            if (OutError)
            {
                *OutError = FString::Printf(TEXT("The engine's band pass cannot ring the %.1f Hz mode for its T60 of %.3f s (the nearest it rings is %.3f s)."), Target.Hz,
                                            Target.T60, Decay > 0.0 && FMath::IsFinite(Decay) ? 6.907755278982137 / Decay : 0.0);
            }
            return false;
        }
        Resonator.ImpulseAmplitude = Amplitude;
        const double Drive = Amplitude * PulseSpectrum(Target.Hz, Bank.ContactS, Bank.SampleRate, Target.DecayPerS);
        const double Gain = Drive > 0.0 ? Target.Amplitude / Drive : 0.0;
        if (!FMath::IsFinite(Drive) || !FMath::IsFinite(Gain) || Gain <= 0.0 || Gain > TNumericLimits<float>::Max())
        {
            if (OutError)
            {
                *OutError = FString::Printf(TEXT("The %.1f Hz mode (T60 %.4f s) gets no playable gain from a %.2f ms contact: it decays too fast for the pulse to drive it."),
                                            Target.Hz, Target.T60, 1000.0 * Bank.ContactS);
            }
            return false;
        }
        Resonator.Gain = float(Gain);
        Bank.Resonators.Add(Resonator);
    }
    return true;
}
} // namespace McpModalSynth

#endif
