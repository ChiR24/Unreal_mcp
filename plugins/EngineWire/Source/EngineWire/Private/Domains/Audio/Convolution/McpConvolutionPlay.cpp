// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionPlay.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"

#include "AudioDevice.h"
#include "DSP/Dsp.h"
#include "Engine/Engine.h"
#include "EffectConvolutionReverb.h"
#include "Sound/SoundEffectSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"

namespace McpConvolutionPlay
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;

constexpr int32 PlayBlock = 1024;

// Broadband: the unfiltered energy per bin, which the onset is read from (ISO 3382-1 A.3.4: 20 dB below the largest).
FMeasure FromCurve(const TArray<FBands>& Curve, const TArray<double>& Broadband, double BinSeconds)
{
    FMeasure Out;
    const McpAcousticTrace::FParameters Iso = McpAcousticTrace::Parameters(Curve, BinSeconds, 0.0);
    Out.T30 = Iso.T30;
    Out.Edt = Iso.Edt;
    Out.C80 = Iso.C80;
    Out.BinSeconds = BinSeconds;
    double Mid = 0.0;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        Out.bT30[Band] = Iso.bT30[Band];
        TArray<double> Energy;
        Energy.SetNumUninitialized(Curve.Num());
        for (int32 Bin = 0; Bin < Curve.Num(); ++Bin)
        {
            Energy[Bin] = Curve[Bin][Band];
        }
        Out.Decay[Band] = McpAcousticTrace::Schroeder(Energy);
    }
    for (const FBands& Bin : Curve)
    {
        Mid += 0.5 * (Bin[2] + Bin[3]);
    }
    Out.LevelDb = Mid > 0.0 ? 10.0 * FMath::LogX(10.0, Mid) : -999.0;
    double Peak = 0.0;
    for (const double Energy : Broadband)
    {
        Peak = FMath::Max(Peak, Energy);
    }
    for (int32 Bin = 0; Bin < Broadband.Num() && Peak > 0.0; ++Bin)
    {
        if (Broadband[Bin] >= 1e-2 * Peak)
        {
            Out.OnsetMs = Bin * BinSeconds * 1000.0;
            break;
        }
    }
    return Out;
}
} // namespace

bool HasDevice(FString& OutError)
{
    // The convolution maps its channels with the audio mixer's channel maps, which a running audio device sets up.
    if (GEngine && GEngine->GetMainAudioDeviceRaw())
    {
        return true;
    }
    OutError = TEXT("No audio device is running: the engine's convolution reverb needs one (start the editor with sound, or -DeterministicAudio).");
    return false;
}

bool Play(const USubmixEffectConvolutionReverbPreset& Preset, TArray<float>& OutLeft, TArray<float>& OutRight, double& OutSampleRate, FString& OutError)
{
    const UAudioImpulseResponse* Ir = Preset.ImpulseResponse;
    if (!Ir || Ir->NumChannels <= 0 || Ir->ImpulseResponse.Num() == 0)
    {
        OutError = FString::Printf(TEXT("%s has no impulse response."), *Preset.GetName());
        return false;
    }
    if (!HasDevice(OutError))
    {
        return false;
    }
    // The submix effect itself, made from the preset and set up as the audio mixer sets up a submix's effect chain
    // (its convolution built on this thread, in Init), then run block by block as the mixer runs it.
    OutSampleRate = Ir->SampleRate > 0 ? double(Ir->SampleRate) : 48000.0;
    USubmixEffectConvolutionReverbPreset& Mutable = const_cast<USubmixEffectConvolutionReverbPreset&>(Preset);
    FSoundEffectSubmixInitData Init;
    Init.SampleRate = float(OutSampleRate);
    Init.ParentPresetUniqueId = Mutable.GetUniqueID();
    const TSharedPtr<FSoundEffectSubmix, ESPMode::ThreadSafe> Effect = USoundEffectPreset::CreateInstance<FSoundEffectSubmixInitData, FSoundEffectSubmix>(Init, Mutable);
    if (!Effect.IsValid())
    {
        OutError = FString::Printf(TEXT("%s made no effect."), *Preset.GetName());
        return false;
    }
    Effect->SetEnabled(true); // as the mixer does when it puts an effect in a submix's chain
    const int32 Frames = Ir->ImpulseResponse.Num() / Ir->NumChannels + 2 * PlayBlock;
    Audio::FAlignedFloatBuffer In, Out;
    In.SetNumZeroed(2 * PlayBlock);
    Out.SetNumZeroed(2 * PlayBlock);
    OutLeft.Reset(Frames);
    OutRight.Reset(Frames);
    bool bPlayed = true;
    for (int32 Done = 0; Done < Frames && bPlayed; Done += PlayBlock)
    {
        FMemory::Memzero(In.GetData(), In.Num() * sizeof(float));
        FMemory::Memzero(Out.GetData(), Out.Num() * sizeof(float));
        if (Done == 0)
        {
            In[0] = In[1] = UE_INV_SQRT_2; // a unit source panned to the middle, at equal power
        }
        FSoundEffectSubmixInputData InData;
        InData.NumFrames = PlayBlock;
        InData.NumChannels = 2;
        InData.NumDeviceChannels = 2;
        InData.AudioBuffer = &In;
        FSoundEffectSubmixOutputData OutData;
        OutData.AudioBuffer = &Out;
        OutData.NumChannels = 2;
        bPlayed = Effect->ProcessAudio(InData, OutData);
        for (int32 Frame = 0; Frame < PlayBlock; ++Frame)
        {
            OutLeft.Add(Out[2 * Frame]);
            OutRight.Add(Out[2 * Frame + 1]);
        }
    }
    USoundEffectPreset::UnregisterInstance(Effect);
    if (!bPlayed)
    {
        OutError = FString::Printf(TEXT("%s's effect did not run."), *Preset.GetName());
    }
    return bPlayed;
}

FMeasure Measure(const TArray<float>& Left, const TArray<float>& Right, double SampleRate)
{
    // Each band's energy over what a unit Dirac carries in it (the direct sound's 1 m from the source), both ears.
    const int32 PerBin = FMath::Max(1, FMath::RoundToInt32(SampleRate / 1000.0));
    TArray<FBands> Curve, CurveRight;
    McpConvolutionSynth::BandCurves(Left, Right, SampleRate, PerBin, Curve, CurveRight);
    for (int32 Bin = 0; Bin < Curve.Num(); ++Bin)
    {
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Curve[Bin][Band] += CurveRight[Bin][Band];
        }
    }
    TArray<double> Broadband;
    Broadband.SetNumZeroed(Curve.Num());
    for (int32 I = 0; I < Left.Num(); ++I)
    {
        Broadband[I / PerBin] += double(Left[I]) * Left[I] + (I < Right.Num() ? double(Right[I]) * Right[I] : 0.0);
    }
    FMeasure Out = FromCurve(Curve, Broadband, PerBin / SampleRate);
    // IACC_E: the early 80 ms of the two ears, their normalised cross-correlation at its largest within 1 ms.
    const int32 Early = FMath::Min(Left.Num(), int32(0.08 * SampleRate)), Lag = int32(0.001 * SampleRate);
    double LL = 0.0, RR = 0.0;
    for (int32 I = 0; I < Early; ++I)
    {
        LL += double(Left[I]) * Left[I];
        RR += double(Right[I]) * Right[I];
    }
    for (int32 Tau = -Lag; Tau <= Lag && LL > 0.0 && RR > 0.0; ++Tau)
    {
        double LR = 0.0;
        for (int32 I = FMath::Max(0, -Tau); I < Early && I + Tau < Early; ++I)
        {
            LR += double(Left[I]) * Right[I + Tau];
        }
        Out.Iacc = FMath::Max(Out.Iacc, FMath::Abs(LR) / FMath::Sqrt(LL * RR));
    }
    return Out;
}

FBands T30Over(const FMeasure& Played, const FMeasure& Room)
{
    FBands Out;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        // ISO 3382-1's T30 span, found on the room's curve.
        const TArray<double>& Span = Room.Decay[Band];
        int32 From = 0;
        while (From < Span.Num() && Span[From] > -5.0)
        {
            ++From;
        }
        int32 To = From;
        while (To < Span.Num() && Span[To] >= -35.0)
        {
            ++To;
        }
        double SumT = 0.0, SumL = 0.0, SumTT = 0.0, SumTL = 0.0;
        int32 Count = 0;
        const TArray<double>& Read = Played.Decay[Band];
        for (int32 Bin = 0; Bin < Read.Num(); ++Bin)
        {
            const double T = Bin * Played.BinSeconds;
            if (T < From * Room.BinSeconds || T >= To * Room.BinSeconds || Read[Bin] <= McpAcousticTrace::ExhaustedDb)
            {
                continue;
            }
            SumT += T;
            SumL += Read[Bin];
            SumTT += T * T;
            SumTL += T * Read[Bin];
            ++Count;
        }
        const double Slope = Count >= 3 ? (Count * SumTL - SumT * SumL) / (Count * SumTT - SumT * SumT) : 0.0;
        Out[Band] = Slope < 0.0 ? -60.0 / Slope : 0.0;
    }
    return Out;
}

FMeasure MeasureTraced(const TArray<McpAcousticTrace::FResponse>& Responses, double SampleRate)
{
    TArray<FBands> Curve;
    if (Responses.Num() == 0)
    {
        return FMeasure();
    }
    const double BinSeconds = Responses[0].BinSeconds;
    for (const McpAcousticTrace::FResponse& Response : Responses)
    {
        const int32 Offset = FMath::RoundToInt32(Response.DirectSeconds / BinSeconds);
        const double Scale = Response.DirectAtMetre > 0.0 ? 1.0 / (Response.DirectAtMetre * Responses.Num()) : 0.0;
        Curve.SetNumZeroed(FMath::Max(Curve.Num(), Response.Late.Num() - Offset));
        for (int32 Bin = Offset; Bin < Response.Late.Num(); ++Bin)
        {
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                Curve[Bin - Offset][Band] += Response.Late[Bin][Band] * Scale;
            }
        }
    }
    // The early reflections are the first receiver's, as the synthesized response has them.
    const McpAcousticTrace::FResponse& First = Responses[0];
    for (const McpAcousticTrace::FReflection& Image : First.Images)
    {
        const int32 Bin = FMath::FloorToInt32((Image.Seconds - First.DirectSeconds) / BinSeconds);
        for (int32 Band = 0; Bin >= 0 && Bin < Curve.Num() && Band < Bands; ++Band)
        {
            Curve[Bin][Band] += Image.Energy[Band] / FMath::Max(First.DirectAtMetre, 1e-20);
        }
    }
    TArray<double> Broadband;
    for (const FBands& Bin : Curve)
    {
        double Sum = 0.0;
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Sum += Bin[Band];
        }
        Broadband.Add(Sum);
    }
    McpConvolutionSynth::BandSmear(Curve, SampleRate, FMath::Max(1, FMath::RoundToInt32(SampleRate * BinSeconds)));
    return FromCurve(Curve, Broadband, BinSeconds);
}
} // namespace McpConvolutionPlay

#endif
