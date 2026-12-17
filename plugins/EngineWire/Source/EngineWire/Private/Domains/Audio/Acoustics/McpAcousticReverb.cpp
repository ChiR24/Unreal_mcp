// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticReverb.h"

namespace McpAcousticReverb
{
namespace
{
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

// A decay whose T30 was not measured in the window is longer than the window: never a T20 estimate.
double ReadT30(const FHeard& Heard) { return Heard.bT30Read ? Heard.T30Mid : 1e9; }
double ReadLateHigh(const FHeard& Heard) { return Heard.LateHighRatio; }
double ReadEarlyLate(const FHeard& Heard) { return Heard.EarlyLateDb; }
double ReadEarlyHigh(const FHeard& Heard) { return Heard.EarlyHighRatio; }

// How far a heard energy ratio is from the room's, in dB; endless when one of them holds no energy and the other does.
double OffDb(double Heard, double Target)
{
    if (Heard > 0.0 && Target > 0.0)
    {
        return FMath::Abs(10.0 * FMath::LogX(10.0, Heard / Target));
    }
    return Heard == Target ? 0.0 : TNumericLimits<double>::Max();
}

// Every reading outside SolveTolerance, each said as what the plate plays against the room. The same check ends the
// rounds (no reading off) and, after the last one, names what the plate could not reach.
TArray<FString> OffTarget(const FTarget& Target, const FHeard& Heard)
{
    const FTolerance& Tol = SolveTolerance;
    TArray<FString> Off;
    if (!Heard.bT30Read)
    {
        Off.Add(TEXT("the plate reverb's mid-band decay did not fall 35 dB while read: its T30 is not measured"));
    }
    else if (FMath::Abs(Heard.T30Mid - Target.T30Mid) > Tol.T30Mid * Target.T30Mid)
    {
        Off.Add(FString::Printf(TEXT("the plate reverb reaches mid-band T30 %.2f s, not the room's %.2f s"), Heard.T30Mid, Target.T30Mid));
    }
    if (!Heard.bHighRead)
    {
        Off.Add(TEXT("the plate reverb's 2-4 kHz decay did not fall 35 dB while read: its high over mid T30 is not measured"));
    }
    else if (FMath::Abs(Heard.T30HighRatio - Target.T30HighRatio) > Tol.T30HighRatio * Target.T30HighRatio)
    {
        Off.Add(FString::Printf(TEXT("the plate reverb's damping reaches high over mid T30 %.2f at this decay, not the room's %.2f"),
                                Heard.T30HighRatio, Target.T30HighRatio));
    }
    if (FMath::Abs(Heard.EarlyLateDb - Target.EarlyLateDb) > Tol.EarlyLateDb)
    {
        Off.Add(FString::Printf(TEXT("the plate reverb reaches early over late energy %.1f dB, not the room's %.1f dB"),
                                Heard.EarlyLateDb, Target.EarlyLateDb));
    }
    if (OffDb(Heard.LateHighRatio, Target.LateHighRatio) > Tol.HighEnergyDb)
    {
        Off.Add(FString::Printf(TEXT("the plate reverb reaches late high over mid energy %.3f, not the room's %.3f"),
                                Heard.LateHighRatio, Target.LateHighRatio));
    }
    if (OffDb(Heard.EarlyHighRatio, Target.EarlyHighRatio) > Tol.HighEnergyDb)
    {
        Off.Add(FString::Printf(TEXT("the plate reverb reaches early high over mid energy %.3f, not the room's %.3f"),
                                Heard.EarlyHighRatio, Target.EarlyHighRatio));
    }
    return Off;
}
} // namespace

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
        if (OffTarget(Target, Listen(Params, Mix.MixingTime, 48000.0, Mix.Seconds)).IsEmpty())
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
    OutNotes.Append(OffTarget(Target, OutHeard));
    const double Volume = OutHeard.WetEnergy > 0.0 ? FMath::Sqrt(Target.WetOverDry / OutHeard.WetEnergy) : 1.0;
    if (Volume > 1.0)
    {
        OutNotes.Add(FString::Printf(TEXT("the reverb volume would need %.2f, past the engine's 1.0"), Volume));
    }
    Params.Volume = float(FMath::Clamp(Volume, 0.0, 1.0));
    return Params;
}
} // namespace McpAcousticReverb
