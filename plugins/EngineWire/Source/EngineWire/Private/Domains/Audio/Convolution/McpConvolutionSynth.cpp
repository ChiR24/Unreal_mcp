// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionSynth.h"
#include "Domains/Audio/Convolution/McpConvolutionBands.h"

#include "Domains/Audio/McpAudioFft.h"

namespace McpConvolutionSynth
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;

struct FImage
{
    int32 At = 0;
    double Amplitude[2][Bands] = {};
};
} // namespace

FImpulse Synthesize(const McpAcousticTrace::FResponse& Early, const TArray<McpAcousticTrace::FResponse>& Responses, const FSettings& Settings)
{
    FImpulse Out;
    Out.SampleRate = Settings.SampleRate;
    if (Responses.Num() == 0)
    {
        return Out;
    }
    const double BinSeconds = Responses[0].BinSeconds;
    const int32 PerBin = FMath::Max(1, FMath::RoundToInt32(Settings.SampleRate * BinSeconds));
    double Reference = 0.0;
    int32 Bins = 0;
    for (const McpAcousticTrace::FResponse& Response : Responses)
    {
        Reference += Response.DirectAtMetre / Responses.Num();
        Bins = FMath::Max(Bins, Response.Late.Num() - FMath::RoundToInt32(Response.DirectSeconds / BinSeconds));
    }
    Bins = FMath::Min(Bins, FMath::RoundToInt32(Settings.MaxSeconds / BinSeconds));
    if (Reference <= 0.0 || Bins <= 0)
    {
        return Out;
    }
    // The late part per bin after each receiver's own direct sound, averaged over the receivers; each ear's share.
    TArray<double> Late[2][Bands], Target[2][Bands], Carried[2][Bands], Gain[2][Bands];
    for (int32 Ear = 0; Ear < 2; ++Ear)
    {
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Late[Ear][Band].SetNumZeroed(Bins);
            Gain[Ear][Band].Init(1.0, Bins);
        }
    }
    for (const McpAcousticTrace::FResponse& Response : Responses)
    {
        const int32 Offset = FMath::RoundToInt32(Response.DirectSeconds / BinSeconds);
        for (int32 Bin = 0; Bin < Bins && Bin + Offset < Response.Late.Num(); ++Bin)
        {
            const FBands& All = Response.Late[Bin + Offset];
            const FBands& FromLeft = Response.LateLeft[Bin + Offset];
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                // Equal-power panning over a half space gives its ear three quarters of what arrives from it.
                const double L = 0.25 * All[Band] + 0.5 * FromLeft[Band];
                Late[0][Band][Bin] += L / Reference / Responses.Num();
                Late[1][Band][Bin] += (All[Band] - L) / Reference / Responses.Num();
            }
        }
    }
    const int32 Samples = Bins * PerBin;
    TArray<FImage> Images;
    for (const McpAcousticTrace::FReflection& Reflection : Early.Images)
    {
        FImage Image;
        Image.At = FMath::RoundToInt32((Reflection.Seconds - Early.DirectSeconds) * Settings.SampleRate);
        if (Image.At < 0 || Image.At >= Samples)
        {
            continue;
        }
        const double Y = FMath::Clamp(Reflection.Arrival.Y, -1.0, 1.0);
        const double Pan[2] = {FMath::Sqrt(0.5 * (1.0 - Y)), FMath::Sqrt(0.5 * (1.0 + Y))};
        for (int32 Ear = 0; Ear < 2; ++Ear)
        {
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                Image.Amplitude[Ear][Band] = FMath::Sqrt(FMath::Max(Reflection.Energy[Band], 0.0) / Reference) * Pan[Ear];
            }
        }
        Images.Add(Image);
    }
    for (int32 Ear = 0; Ear < 2; ++Ear)
    {
        // What the traced energy reads through the bands: their time spread on it (an envelope no band can follow
        // faster, such as a lone ray in one bin, is heard spread). The late part alone, read so, is what each band's
        // noise is weighted by.
        TArray<FBands> Sharp;
        Sharp.SetNumZeroed(Bins);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            for (int32 Bin = 0; Bin < Bins; ++Bin)
            {
                Sharp[Bin][Band] = Late[Ear][Band][Bin];
            }
        }
        TArray<FBands> Alone = Sharp;
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            for (const FImage& Image : Images)
            {
                Sharp[Image.At / PerBin][Band] += FMath::Square(Image.Amplitude[Ear][Band]);
            }
        }
        BandSmear(Sharp, Settings.SampleRate, PerBin);
        BandSmear(Alone, Settings.SampleRate, PerBin);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Target[Ear][Band].SetNumZeroed(Bins);
            Carried[Ear][Band].SetNumZeroed(Bins);
            for (int32 Bin = 0; Bin < Bins; ++Bin)
            {
                Target[Ear][Band][Bin] = Sharp[Bin][Band];
                Carried[Ear][Band][Bin] = Alone[Bin][Band];
            }
        }
    }

    // The two ears' sequences split into the bands; each band's weight per bin from the arrivals a bin expects.
    const int32 Size = McpAudioFft::SizeFor(Samples + int32(PadSeconds * Settings.SampleRate));
    const TArray<float> Mask = Masks(Size, Settings.SampleRate, false);
    FRandomStream Random(int32(Settings.Seed));
    const TArray<float> SequenceL = DiracSequence(Samples, Settings.SampleRate, Responses[0].DirectSeconds, Settings.VolumeM3, Random);
    const TArray<float> SequenceR = DiracSequence(Samples, Settings.SampleRate, Responses[0].DirectSeconds, Settings.VolumeM3, Random);
    TArray<double> Re, Im;
    Stereo(SequenceL, SequenceR, Size, Re, Im);
    McpAudioFft::Transform(Re, Im, false);
    TArray<float> Noise[2][Bands];
    TArray<double> BandRe, BandIm;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        BandRe = Re;
        BandIm = Im;
        for (int32 K = 0; K < Size; ++K)
        {
            BandRe[K] *= Mask[Band * Size + K];
            BandIm[K] *= Mask[Band * Size + K];
        }
        McpAudioFft::Transform(BandRe, BandIm, true);
        Noise[0][Band].SetNumUninitialized(Samples);
        Noise[1][Band].SetNumUninitialized(Samples);
        for (int32 I = 0; I < Samples; ++I)
        {
            Noise[0][Band][I] = float(BandRe[I]);
            Noise[1][Band][I] = float(BandIm[I]);
        }
    }
    TArray<double> Base[2][Bands];
    for (int32 Ear = 0; Ear < 2; ++Ear)
    {
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            // Weighted by the traced late energy as the band reads it: no faster than the band can follow, so a lone
            // ray's bin does not modulate it into its neighbours' bands, and no slower, so the decay's gaps and late
            // arrivals stay where the tracing found them.
            const TArray<double>& Expected = Carried[Ear][Band];
            Base[Ear][Band].SetNumZeroed(Bins);
            for (int32 Bin = 0; Bin < Bins; ++Bin)
            {
                const double Since = (Bin + 0.5) * BinSeconds + Responses[0].DirectSeconds;
                const double PerSample =
                    FMath::Min(4.0 * PI * FMath::Pow(McpAcoustic::SpeedOfSound / 100.0, 3.0) * Since * Since / FMath::Max(Settings.VolumeM3, 1.0) / Settings.SampleRate, 1.0);
                Base[Ear][Band][Bin] = FMath::Sqrt(Expected[Bin] / (FMath::Max(PerSample, 1e-9) * PerBin));
            }
        }
    }

    auto Render = [&]()
    {
        Out.Left.Init(0.0f, Samples);
        Out.Right.Init(0.0f, Samples);
        for (int32 Ear = 0; Ear < 2; ++Ear)
        {
            TArray<float>& Into = Ear == 0 ? Out.Left : Out.Right;
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                TArray<double> Weight;
                Weight.SetNumUninitialized(Bins);
                for (int32 Bin = 0; Bin < Bins; ++Bin)
                {
                    Weight[Bin] = Base[Ear][Band][Bin] * FMath::Sqrt(Gain[Ear][Band][Bin]);
                }
                for (int32 I = 0; I < Samples; ++I)
                {
                    const double At = (double(I) + 0.5) / PerBin - 0.5;
                    const int32 Bin = FMath::Clamp(FMath::FloorToInt32(At), 0, Bins - 1), Next = FMath::Min(Bin + 1, Bins - 1);
                    const double Blend = FMath::Clamp(At - Bin, 0.0, 1.0);
                    Into[I] += float(Noise[Ear][Band][I] * (Weight[Bin] * (1.0 - Blend) + Weight[Next] * Blend));
                }
            }
        }
        if (Images.Num() == 0)
        {
            return;
        }
        TArray<double> SumRe, SumIm;
        SumRe.SetNumZeroed(Size);
        SumIm.SetNumZeroed(Size);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            BandRe.Init(0.0, Size);
            BandIm.Init(0.0, Size);
            for (const FImage& Image : Images)
            {
                const int32 Bin = Image.At / PerBin;
                BandRe[Image.At] += Image.Amplitude[0][Band] * FMath::Sqrt(Gain[0][Band][Bin]);
                BandIm[Image.At] += Image.Amplitude[1][Band] * FMath::Sqrt(Gain[1][Band][Bin]);
            }
            McpAudioFft::Transform(BandRe, BandIm, false);
            for (int32 K = 0; K < Size; ++K)
            {
                SumRe[K] += BandRe[K] * Mask[Band * Size + K];
                SumIm[K] += BandIm[K] * Mask[Band * Size + K];
            }
        }
        McpAudioFft::Transform(SumRe, SumIm, true);
        for (int32 I = 0; I < Samples; ++I)
        {
            Out.Left[I] += float(SumRe[I]);
            Out.Right[I] += float(SumIm[I]);
        }
    };

    // Measured as judged, each band's gains corrected toward the traced energy, then toward its Schroeder curve (each
    // bin by the traced over heard energy from it on: what a band's noise happened to carry later is taken back
    // there); last each synthesis band scaled by its measured band's traced over heard total, an approximate
    // correction: a synthesis band also reaches the neighbouring measured bands through the crossovers, which scaling
    // it cannot take back.
    TArray<FBands> Curve[2];
    const int32 Last = Settings.Passes + Settings.DecayPasses;
    for (int32 Pass = 0; Pass <= Last; ++Pass)
    {
        Render();
        BandCurves(Out.Left, Out.Right, Settings.SampleRate, PerBin, Curve[0], Curve[1]);
        for (int32 Ear = 0; Ear < 2; ++Ear)
        {
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                TArray<double> Heard;
                Heard.SetNumZeroed(Bins);
                double HeardTotal = 0.0, TargetTotal = 0.0;
                for (int32 Bin = 0; Bin < Bins; ++Bin)
                {
                    Heard[Bin] = Curve[Ear][Bin][Band];
                    HeardTotal += Heard[Bin];
                    TargetTotal += Target[Ear][Band][Bin];
                }
                if (Pass == Last)
                {
                    const double Scale = HeardTotal > 0.0 ? TargetTotal / HeardTotal : 1.0;
                    for (double& Value : Gain[Ear][Band])
                    {
                        Value *= Scale;
                    }
                    continue;
                }
                Correct(Gain[Ear][Band], Target[Ear][Band], Heard, Pass >= Settings.Passes);
            }
        }
    }
    Render();
    return Out;
}
} // namespace McpConvolutionSynth

#endif
