// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticReverb.h"

#include "Domains/Audio/Acoustics/McpAcousticTrace.h"
#include "SubmixEffects/AudioMixerSubmixEffectReverb.h"

namespace McpAcousticReverb
{
namespace
{
constexpr int32 ReverbBlock = 512;
constexpr int32 ReverbBands[4] = {2, 3, 4, 5}; // 500 Hz, 1 kHz (mid); 2 kHz, 4 kHz (high)

struct FBandRead
{
    double T30 = 0.0, Early = 0.0, Late = 0.0;
    bool bRead = false;
};

FBandRead ReadBand(const TArray<float>& Left, const TArray<float>& Right, int32 Band, double SampleRate, double MixingTime)
{
    TArray<float> L = Left, R = Right;
    McpAcoustic::OctaveFilter(L, McpAcoustic::BandHz[Band], SampleRate);
    McpAcoustic::OctaveFilter(R, McpAcoustic::BandHz[Band], SampleRate);
    const int32 PerBin = FMath::Max(1, int32(SampleRate / 1000.0));
    TArray<double> Bins;
    Bins.SetNumZeroed(L.Num() / PerBin + 1);
    FBandRead Out;
    for (int32 I = 0; I < L.Num(); ++I)
    {
        const double Energy = double(L[I]) * L[I] + double(R[I]) * R[I];
        Bins[I / PerBin] += Energy;
        (I < MixingTime * SampleRate ? Out.Early : Out.Late) += Energy;
    }
    const TArray<double> Db = McpAcousticTrace::Schroeder(Bins);
    TOptional<double> T = McpAcousticTrace::DecayTime(Db, 0.001, -5.0, -35.0);
    if (!T.IsSet())
    {
        T = McpAcousticTrace::DecayTime(Db, 0.001, -5.0, -25.0);
    }
    Out.bRead = T.IsSet();
    Out.T30 = T.Get(0.0);
    return Out;
}

// How each reading listens: the room's mixing time, and long enough to read a decay as long as the room's.
struct FWindow
{
    double MixingTime = 0.05, Seconds = 25.0;
};

// Bisection on one parameter for one reading, either way round (the engine maps several parameters backwards).
float Bisect(FParams& Params, float FParams::*Field, float Low, float High, double Target, const FWindow& Window,
             double (*Read)(const FHeard&), bool bLog, int32 Steps, FString& OutLimit)
{
    const auto At = [&](float Value)
    {
        Params.*Field = Value;
        return Read(Listen(Params, Window.MixingTime, 48000.0, Window.Seconds));
    };
    OutLimit.Reset();
    const double AtLow = At(Low), AtHigh = At(High);
    const bool bRising = AtHigh >= AtLow;
    if ((bRising && Target <= AtLow) || (!bRising && Target >= AtLow))
    {
        OutLimit = FString::Printf(TEXT("%.3g at the end of its range (the engine reaches %.3g)"), Low, AtLow);
        return Params.*Field = Low;
    }
    if ((bRising && Target >= AtHigh) || (!bRising && Target <= AtHigh))
    {
        OutLimit = FString::Printf(TEXT("%.3g at the end of its range (the engine reaches %.3g)"), High, AtHigh);
        return Params.*Field = High;
    }
    double A = Low, B = High;
    for (int32 Step = 0; Step < Steps; ++Step)
    {
        const double Mid = bLog ? FMath::Sqrt(A * B) : 0.5 * (A + B);
        const double Value = At(float(Mid));
        ((Value < Target) == bRising ? A : B) = Mid;
    }
    return Params.*Field = float(bLog ? FMath::Sqrt(A * B) : 0.5 * (A + B));
}

double ReadT30(const FHeard& Heard) { return Heard.bDecayRead ? Heard.T30Mid : 1e9; } // unread: longer than the window
double ReadLateHigh(const FHeard& Heard) { return Heard.LateHighRatio; }
double ReadEarlyLate(const FHeard& Heard) { return Heard.EarlyLateDb; }
double ReadEarlyHigh(const FHeard& Heard) { return Heard.EarlyHighRatio; }
} // namespace

FHeard Listen(const FParams& Params, double MixingTime, double SampleRate, double MaxSeconds)
{
    FSubmixEffectReverb Effect;
    FSoundEffectSubmixInitData Init;
    Init.SampleRate = float(SampleRate);
    Effect.Init(Init);
    FAudioReverbEffect Reverb;
    Reverb.Volume = 1.0f;
    Reverb.Density = Params.Density;
    Reverb.Diffusion = Params.Diffusion;
    Reverb.Gain = Params.Gain;
    Reverb.GainHF = Params.GainHF;
    Reverb.DecayTime = Params.DecayTime;
    Reverb.DecayHFRatio = Params.DecayHFRatio;
    Reverb.ReflectionsGain = Params.ReflectionsGain;
    Reverb.ReflectionsDelay = Params.ReflectionsDelay;
    Reverb.LateGain = Params.LateGain;
    Reverb.LateDelay = Params.LateDelay;
    Reverb.AirAbsorptionGainHF = Params.AirAbsorptionGainHF;
    Reverb.bBypassEarlyReflections = Params.bBypassEarlyReflections;
    Reverb.bBypassLateReflections = Params.bBypassLateReflections;
    Effect.SetParameters(Reverb);

    // Until the tail has fallen 60 dB below its loudest block (past 35 dB in every band read), at most MaxSeconds.
    const int32 MaxFrames = int32(SampleRate * FMath::Clamp(MaxSeconds, 0.5, 25.0)), MinFrames = int32(SampleRate * (0.3 + Params.ReflectionsDelay + Params.LateDelay));
    TArray<float> Left, Right;
    Audio::FAlignedFloatBuffer In, Out;
    In.SetNumZeroed(ReverbBlock * 2);
    Out.SetNumZeroed(ReverbBlock * 2);
    double Loudest = 0.0;
    for (int32 Done = 0; Done < MaxFrames; Done += ReverbBlock)
    {
        FMemory::Memzero(In.GetData(), In.Num() * sizeof(float));
        FMemory::Memzero(Out.GetData(), Out.Num() * sizeof(float));
        if (Done == 0)
        {
            In[0] = In[1] = 1.0f;
        }
        FSoundEffectSubmixInputData InData;
        InData.NumFrames = ReverbBlock;
        InData.NumChannels = 2;
        InData.NumDeviceChannels = 2;
        InData.AudioBuffer = &In;
        FSoundEffectSubmixOutputData OutData;
        OutData.AudioBuffer = &Out;
        OutData.NumChannels = 2;
        Effect.OnProcessAudio(InData, OutData);
        double Block = 0.0;
        for (int32 Frame = 0; Frame < ReverbBlock; ++Frame)
        {
            Left.Add(Out[2 * Frame]);
            Right.Add(Out[2 * Frame + 1]);
            Block += double(Out[2 * Frame]) * Out[2 * Frame] + double(Out[2 * Frame + 1]) * Out[2 * Frame + 1];
        }
        Loudest = FMath::Max(Loudest, Block);
        if (Done >= MinFrames && Block < 1e-6 * Loudest)
        {
            break;
        }
    }
    FHeard Heard;
    FBandRead Read[4];
    double DryMid = 0.0;
    for (int32 I = 0; I < 4; ++I)
    {
        Read[I] = ReadBand(Left, Right, ReverbBands[I], SampleRate, MixingTime);
        Heard.T30[ReverbBands[I]] = Read[I].T30;
        if (I < 2)
        {
            // The dry impulse in both channels through the same band, what the wet level is measured against.
            TArray<float> Dry;
            Dry.SetNumZeroed(4096);
            Dry[0] = 1.0f;
            McpAcoustic::OctaveFilter(Dry, McpAcoustic::BandHz[ReverbBands[I]], SampleRate);
            for (const float Sample : Dry)
            {
                DryMid += 2.0 * double(Sample) * Sample;
            }
        }
    }
    Heard.bDecayRead = Read[0].bRead && Read[1].bRead;
    Heard.T30Mid = 0.5 * (Read[0].T30 + Read[1].T30);
    Heard.T30HighRatio = Heard.T30Mid > 0.0 ? 0.5 * (Read[2].T30 + Read[3].T30) / Heard.T30Mid : 0.0;
    const double EarlyMid = Read[0].Early + Read[1].Early, LateMid = Read[0].Late + Read[1].Late;
    Heard.LateHighRatio = LateMid > 0.0 ? (Read[2].Late + Read[3].Late) / LateMid : 0.0;
    Heard.EarlyHighRatio = EarlyMid > 0.0 ? (Read[2].Early + Read[3].Early) / EarlyMid : 0.0;
    Heard.EarlyLateDb = EarlyMid > 0.0 && LateMid > 0.0 ? 10.0 * FMath::LogX(10.0, EarlyMid / LateMid) : -99.0;
    Heard.WetEnergy = DryMid > 0.0 ? (EarlyMid + LateMid) / DryMid : 0.0;
    return Heard;
}

FParams Solve(const FTarget& Target, FHeard& OutHeard, TArray<FString>& OutNotes)
{
    FParams Params;
    Params.ReflectionsDelay = float(FMath::Clamp(Target.ReflectionsDelay, 0.0, 0.3));
    Params.LateDelay = float(FMath::Clamp(Target.MixingTime - Target.ReflectionsDelay, 0.0, 0.1));
    const FWindow Mix{Target.MixingTime, FMath::Min(25.0, 1.2 * Target.T30Mid + Target.MixingTime + 0.5)};
    FString Limit[5];
    // DecayTime to the mid-band T30 at the plate's present damping, first within a factor of three of the last fit;
    // false when even DecayTime 20 decays too fast.
    const auto FitDecay = [&](int32 Steps)
    {
        const float Last = Params.DecayTime;
        const float Low = FMath::Max(0.1f, Last / 3.0f), High = FMath::Min(20.0f, Last * 3.0f);
        Bisect(Params, &FParams::DecayTime, Low, High, Target.T30Mid, Mix, ReadT30, true, Steps - 2, Limit[0]);
        if (!Limit[0].IsEmpty() && (Params.DecayTime > 0.1f && Params.DecayTime < 20.0f))
        {
            Params.DecayTime = Last;
            Bisect(Params, &FParams::DecayTime, 0.1f, 20.0f, Target.T30Mid, Mix, ReadT30, true, Steps, Limit[0]);
        }
        return Limit[0].IsEmpty() || Params.DecayTime < 10.0f;
    };
    for (int32 Round = 0; Round < 3; ++Round)
    {
        const int32 Steps = Round == 0 ? 8 : 6;
        // The damping (DecayHFRatio) shortens the high bands more than the mid, and every band some: the most damping
        // whose high over mid T30 is still at or above the room's, with DecayTime still reaching the mid-band T30.
        float Low = 0.1f, High = 2.0f;
        for (int32 Step = 0; Step < Steps; ++Step)
        {
            Params.DecayHFRatio = 0.5f * (Low + High);
            const bool bReached = FitDecay(9);
            const bool bTooLong = Params.DecayTime <= 0.11f && !Limit[0].IsEmpty();
            (bTooLong || (bReached && Listen(Params, Mix.MixingTime, 48000.0, Mix.Seconds).T30HighRatio > Target.T30HighRatio) ? Low : High) = Params.DecayHFRatio;
        }
        Params.DecayHFRatio = Low;
        Bisect(Params, &FParams::AirAbsorptionGainHF, 0.0f, 1.0f, Target.LateHighRatio, Mix, ReadLateHigh, false, Steps, Limit[1]);
        Bisect(Params, &FParams::GainHF, 0.0f, 1.0f, Target.EarlyHighRatio, Mix, ReadEarlyHigh, false, Steps, Limit[2]);
        Params.Gain = 1.0f;
        Bisect(Params, &FParams::ReflectionsGain, 0.0f, 3.16f, Target.EarlyLateDb, Mix, ReadEarlyLate, false, Steps, Limit[3]);
        Limit[4].Reset();
        if (!Limit[3].IsEmpty() && Params.ReflectionsGain > 3.0f)
        {
            // The early part is at its loudest and still under the late part: bring the late part down instead.
            Bisect(Params, &FParams::Gain, 0.0f, 1.0f, Target.EarlyLateDb, Mix, ReadEarlyLate, false, Steps + 2, Limit[4]);
            if (Limit[4].IsEmpty())
            {
                Limit[3].Reset();
            }
            else
            {
                // Not even a silent late part brings the early part up to it: the late part (and the decay) stays.
                Params.Gain = 1.0f;
                Limit[4].Reset();
            }
        }
        FitDecay(Steps + 4);
        const FHeard Heard = Listen(Params, Mix.MixingTime, 48000.0, Mix.Seconds);
        const bool bDecay = Target.T30Mid > 0.0 && FMath::Abs(Heard.T30Mid - Target.T30Mid) <= 0.02 * Target.T30Mid;
        const bool bHigh = Target.T30HighRatio > 0.0 && FMath::Abs(Heard.T30HighRatio - Target.T30HighRatio) <= 0.05 * Target.T30HighRatio;
        const bool bBalance = FMath::Abs(Heard.EarlyLateDb - Target.EarlyLateDb) <= 1.0;
        if (bDecay && bHigh && bBalance)
        {
            break;
        }
    }
    const TCHAR* Names[5] = {TEXT("decayTime"), TEXT("airAbsorptionGainHF"), TEXT("gainHF"), TEXT("reflectionsGain"), TEXT("gain")};
    for (int32 I = 0; I < 5; ++I)
    {
        if (!Limit[I].IsEmpty())
        {
            OutNotes.Add(FString::Printf(TEXT("%s held %s"), Names[I], *Limit[I]));
        }
    }
    OutHeard = Listen(Params, Mix.MixingTime);
    if (Target.T30HighRatio > 0.0 && FMath::Abs(OutHeard.T30HighRatio - Target.T30HighRatio) > 0.10 * Target.T30HighRatio)
    {
        OutNotes.Add(FString::Printf(TEXT("the plate reverb's damping reaches high over mid T30 %.2f at this decay, not the room's %.2f"),
                                     OutHeard.T30HighRatio, Target.T30HighRatio));
    }
    const double Volume = OutHeard.WetEnergy > 0.0 ? FMath::Sqrt(Target.WetOverDry / OutHeard.WetEnergy) : 1.0;
    if (Volume > 1.0)
    {
        OutNotes.Add(FString::Printf(TEXT("the reverb volume would need %.2f, past the engine's 1.0"), Volume));
    }
    Params.Volume = float(FMath::Clamp(Volume, 0.0, 1.0));
    return Params;
}
} // namespace McpAcousticReverb
