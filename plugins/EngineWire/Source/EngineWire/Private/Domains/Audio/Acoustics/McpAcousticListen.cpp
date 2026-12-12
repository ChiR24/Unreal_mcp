// Copyright (c) 2025 EngineWire Contributors

// McpAcousticReverb::Listen: the engine's plate reverb run on an impulse and read the way a room's traced response is
// read (octave bands, Schroeder T30, early and late energy).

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
    bool bRead = false; // a decay was read: T30, or the T20 estimate when the band did not fall 35 dB
    bool bT30 = false;  // the T30 itself was measured (-5 to -35 dB)
};

FBandRead ReadBand(const TArray<float>& Left, const TArray<float>& Right, int32 Band, double SampleRate, double MixingTime)
{
    TArray<float> L = Left, R = Right;
    McpAcoustic::OctaveFilter(L, McpAcoustic::BandHz[Band], SampleRate);
    McpAcoustic::OctaveFilter(R, McpAcoustic::BandHz[Band], SampleRate);
    const int32 PerBin = FMath::Max(1, int32(SampleRate / 1000.0));
    TArray<double> Bins;
    Bins.SetNumZeroed(FMath::DivideAndRoundUp(L.Num(), PerBin)); // only bins that hold frames: no unmeasured one at the end
    FBandRead Out;
    for (int32 I = 0; I < L.Num(); ++I)
    {
        const double Energy = double(L[I]) * L[I] + double(R[I]) * R[I];
        Bins[I / PerBin] += Energy;
        (I < MixingTime * SampleRate ? Out.Early : Out.Late) += Energy;
    }
    const TArray<double> Db = McpAcousticTrace::Schroeder(Bins);
    const double BinSeconds = PerBin / SampleRate;
    TOptional<double> T = McpAcousticTrace::DecayTime(Db, BinSeconds, -5.0, -35.0);
    Out.bT30 = T.IsSet();
    if (!T.IsSet())
    {
        T = McpAcousticTrace::DecayTime(Db, BinSeconds, -5.0, -25.0); // an estimate, never a measured T30
    }
    Out.bRead = T.IsSet();
    Out.T30 = T.Get(0.0);
    return Out;
}

// The engine's plate reverb on a unit impulse in both channels: at most MaxFrames frames, the last block cut to fit.
void Play(const FParams& Params, double SampleRate, int32 MaxFrames, TArray<float>& OutLeft, TArray<float>& OutRight)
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

    // Until the tail has fallen 60 dB below its loudest block (past 35 dB in every band read), at most MaxFrames.
    const int32 MinFrames = int32(SampleRate * (0.3 + Params.ReflectionsDelay + Params.LateDelay));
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
        // The engine runs whole blocks; only the frames within MaxFrames are kept and read.
        const int32 Kept = FMath::Min(ReverbBlock, MaxFrames - Done);
        double Block = 0.0;
        for (int32 Frame = 0; Frame < Kept; ++Frame)
        {
            OutLeft.Add(Out[2 * Frame]);
            OutRight.Add(Out[2 * Frame + 1]);
            Block += double(Out[2 * Frame]) * Out[2 * Frame] + double(Out[2 * Frame + 1]) * Out[2 * Frame + 1];
        }
        Loudest = FMath::Max(Loudest, Block);
        if (Done >= MinFrames && Block < 1e-6 * Loudest)
        {
            break;
        }
    }
}
} // namespace

FHeard Listen(const FParams& Params, double MixingTime, double SampleRate, double MaxSeconds)
{
    TArray<float> Left, Right;
    Play(Params, SampleRate, FMath::Max(1, FMath::FloorToInt32(SampleRate * MaxSeconds)), Left, Right);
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
    Heard.bT30Read = Read[0].bT30 && Read[1].bT30;
    Heard.bHighRead = Read[2].bT30 && Read[3].bT30;
    Heard.T30Mid = 0.5 * (Read[0].T30 + Read[1].T30);
    Heard.T30HighRatio = Heard.T30Mid > 0.0 ? 0.5 * (Read[2].T30 + Read[3].T30) / Heard.T30Mid : 0.0;
    const double EarlyMid = Read[0].Early + Read[1].Early, LateMid = Read[0].Late + Read[1].Late;
    Heard.LateHighRatio = LateMid > 0.0 ? (Read[2].Late + Read[3].Late) / LateMid : 0.0;
    Heard.EarlyHighRatio = EarlyMid > 0.0 ? (Read[2].Early + Read[3].Early) / EarlyMid : 0.0;
    Heard.EarlyLateDb = EarlyMid > 0.0 && LateMid > 0.0 ? 10.0 * FMath::LogX(10.0, EarlyMid / LateMid) : -99.0;
    Heard.WetEnergy = DryMid > 0.0 ? (EarlyMid + LateMid) / DryMid : 0.0;
    return Heard;
}
} // namespace McpAcousticReverb
