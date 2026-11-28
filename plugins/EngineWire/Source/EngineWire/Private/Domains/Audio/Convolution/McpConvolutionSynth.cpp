// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Convolution/McpConvolutionSynth.h"

#include "Domains/Audio/McpAudioFft.h"
#include "Math/RandomStream.h"

namespace McpConvolutionSynth
{
namespace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;

constexpr double CrossoverOctaves = 1.0 / 6.0;
constexpr double PadSeconds = 0.1; // room for the masks' zero-phase tails before the transform wraps
constexpr double Damping = 0.7;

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

// Every band's mask over a Size-point spectrum, band after band: amplitudes adding up to one, or (bPower) their square
// roots, whose squares add up to one.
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

// One ear's Dirac sequence: Poisson arrivals at the room's reflection density from Start (s after the direct sound),
// every sample once the density passes the sample rate.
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

// Mean over a window of bins that widens with time (at least 2 either side, 5% of the time after the direct sound).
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

struct FImage
{
    int32 At = 0;
    double Amplitude[2][Bands] = {};
};
} // namespace

void BandCurves(const TArray<float>& Left, const TArray<float>& Right, double SampleRate, int32 PerBin, TArray<FBands>& OutLeft, TArray<FBands>& OutRight)
{
    const int32 Samples = FMath::Max(Left.Num(), Right.Num());
    const int32 Size = McpAudioFft::SizeFor(Samples + int32(PadSeconds * SampleRate));
    const TArray<float> Power = Masks(Size, SampleRate, true);
    OutLeft.Init(FBands(), Samples / PerBin + 1);
    OutRight.Init(FBands(), Samples / PerBin + 1);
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
        for (int32 I = 0; I < Samples && Unit > 0.0; ++I)
        {
            OutLeft[I / PerBin][Band] += BandRe[I] * BandRe[I] / Unit;
            OutRight[I / PerBin][Band] += BandIm[I] * BandIm[I] / Unit;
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
    const TArray<FBands> Sharp = Curve;
    for (int32 Bin = 0; Bin < Curve.Num(); ++Bin)
    {
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            double Value = 0.0;
            for (int32 K = -Reach; K <= Reach; ++K)
            {
                const double Weight = Kernel[Band][K + Reach];
                if (Weight > 1e-12 && Bin - K >= 0 && Bin - K < Sharp.Num())
                {
                    Value += Weight * Sharp[Bin - K][Band];
                }
            }
            Curve[Bin][Band] = Value;
        }
    }
}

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
    TArray<double> Late[2][Bands], Target[2][Bands], Gain[2][Bands];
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
        // faster, such as a lone ray in one bin, is heard spread).
        TArray<FBands> Sharp;
        Sharp.SetNumZeroed(Bins);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            for (int32 Bin = 0; Bin < Bins; ++Bin)
            {
                Sharp[Bin][Band] = Late[Ear][Band][Bin];
            }
            for (const FImage& Image : Images)
            {
                Sharp[Image.At / PerBin][Band] += FMath::Square(Image.Amplitude[Ear][Band]);
            }
        }
        BandSmear(Sharp, Settings.SampleRate, PerBin);
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Target[Ear][Band].SetNumZeroed(Bins);
            for (int32 Bin = 0; Bin < Bins; ++Bin)
            {
                Target[Ear][Band][Bin] = Sharp[Bin][Band];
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
            Base[Ear][Band].SetNumZeroed(Bins);
            for (int32 Bin = 0; Bin < Bins; ++Bin)
            {
                const double Since = (Bin + 0.5) * BinSeconds + Responses[0].DirectSeconds;
                const double PerSample =
                    FMath::Min(4.0 * PI * FMath::Pow(McpAcoustic::SpeedOfSound / 100.0, 3.0) * Since * Since / FMath::Max(Settings.VolumeM3, 1.0) / Settings.SampleRate, 1.0);
                Base[Ear][Band][Bin] = FMath::Sqrt(Late[Ear][Band][Bin] / (FMath::Max(PerSample, 1e-9) * PerBin));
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

    // Measured as judged, each band's gains corrected toward the traced energy; last the totals pinned.
    TArray<FBands> Curve[2];
    for (int32 Pass = 0; Pass <= Settings.Passes; ++Pass)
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
                if (Pass == Settings.Passes)
                {
                    const double Scale = HeardTotal > 0.0 ? TargetTotal / HeardTotal : 1.0;
                    for (double& Value : Gain[Ear][Band])
                    {
                        Value *= Scale;
                    }
                    continue;
                }
                const TArray<double> Want = Smoothed(Target[Ear][Band]), Have = Smoothed(Heard);
                for (int32 Bin = 0; Bin < Bins; ++Bin)
                {
                    const double Ratio = Have[Bin] > 1e-30 ? FMath::Clamp(Want[Bin] / Have[Bin], 0.25, 4.0) : 1.0;
                    Gain[Ear][Band][Bin] *= FMath::Pow(Ratio, Damping);
                }
            }
        }
    }
    Render();
    return Out;
}
} // namespace McpConvolutionSynth
