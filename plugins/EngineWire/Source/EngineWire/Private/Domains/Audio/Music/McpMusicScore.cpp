// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicScore.h"
#include "Sound/SoundWave.h"

namespace McpMusicScore
{
namespace
{
// Normalized cross correlation of Window frames of the stem's mid signal at A and at B; false (none) when either window
// is silent.
bool Correlation(const FStem& Stem, int32 A, int32 B, int32 Window, double& Out)
{
    double Sab = 0.0, Saa = 0.0, Sbb = 0.0;
    for (int32 N = 0; N < Window; ++N)
    {
        const double X = double(Stem.Left[A + N]) + Stem.Right[A + N], Y = double(Stem.Left[B + N]) + Stem.Right[B + N];
        Sab += X * Y;
        Saa += X * X;
        Sbb += Y * Y;
    }
    Out = Saa > 0.0 && Sbb > 0.0 ? Sab / FMath::Sqrt(Saa * Sbb) : 0.0;
    return Saa > 0.0 && Sbb > 0.0;
}
} // namespace

bool LoadStem(USoundWave* Wave, FStem& Out, FString& OutError)
{
    Out.Wave = Wave;
#if WITH_EDITOR
    TArray<uint8> Pcm;
    uint32 Rate = 0;
    uint16 Channels = 0;
    if (!Wave || !Wave->GetImportedSoundWaveData(Pcm, Rate, Channels) || Rate == 0 || Channels == 0)
    {
        OutError = FString::Printf(TEXT("%s has no imported PCM to analyze (a procedural or cooked wave)."), Wave ? *Wave->GetPathName() : TEXT("The stem"));
        return false;
    }
    if (Channels > 2)
    {
        OutError = FString::Printf(TEXT("%s has %d channels; stems are mono or stereo."), *Wave->GetPathName(), int32(Channels));
        return false;
    }
    const int16* Samples = reinterpret_cast<const int16*>(Pcm.GetData());
    Out.Channels = Channels;
    Out.Frames = Pcm.Num() / int32(sizeof(int16)) / Channels;
    Out.Left.SetNumUninitialized(Out.Frames);
    Out.Right.SetNumUninitialized(Out.Frames);
    Out.PeakLinear = 0.0;
    for (int32 F = 0; F < Out.Frames; ++F)
    {
        Out.Left[F] = Samples[F * Channels] / 32768.f;
        Out.Right[F] = Channels == 2 ? Samples[F * Channels + 1] / 32768.f : Out.Left[F];
        Out.PeakLinear = FMath::Max(Out.PeakLinear, double(FMath::Max(FMath::Abs(Out.Left[F]), FMath::Abs(Out.Right[F]))));
    }
    Out.Path = Wave->GetPathName();
    Out.SampleRate = double(Rate);
    return true;
#else
    OutError = TEXT("Stems are analyzed from their imported PCM, which only the editor holds.");
    return false;
#endif
}

TArray<float> Mix(const FScore& Score)
{
    int32 Frames = 0;
    for (const FStem& Stem : Score.Stems)
    {
        Frames = FMath::Max(Frames, Stem.Frames);
    }
    TArray<float> Out;
    Out.Init(0.f, Frames);
    for (const FStem& Stem : Score.Stems)
    {
        for (int32 F = 0; F < Stem.Frames; ++F)
        {
            Out[F] += 0.5f * (Stem.Left[F] + Stem.Right[F]);
        }
    }
    return Out;
}

bool Plan(FScore& Score, double KnownBpm, FString& OutError)
{
    if (Score.Stems.Num() == 0)
    {
        OutError = TEXT("No stems.");
        return false;
    }
    Score.SampleRate = Score.Stems[0].SampleRate;
    for (const FStem& Stem : Score.Stems)
    {
        if (Stem.SampleRate != Score.SampleRate)
        {
            OutError = FString::Printf(TEXT("The stems are at different sample rates (%s at %.0f Hz, %s at %.0f Hz); one piece's stems share one."), *Score.Stems[0].Path,
                                       Score.SampleRate, *Stem.Path, Stem.SampleRate);
            return false;
        }
    }
    McpBeatTrack::FOptions Options;
    Options.BeatsPerBar = Score.BeatsPerBar;
    Options.KnownBpm = KnownBpm;
    Score.Beats = McpBeatTrack::Track(Mix(Score), Score.SampleRate, Options);
    if (!Score.Beats.bValid)
    {
        OutError = TEXT("No beat was found in the stems' mix (under four seconds of music, or no onsets).");
        return false;
    }
    const double SR = Score.SampleRate;
    const double BarGuess = Score.BeatsPerBar * Score.Beats.PeriodS * SR;
    int32 Start = FMath::RoundToInt(Score.Beats.FirstDownbeatS * SR);
    if (Start < FMath::RoundToInt(0.01 * SR))
    {
        Start = 0; // music that opens on its downbeat
    }
    // The tempo's uncertainty (least squares over the beats: sd of the slope = jitter sqrt(12 / N^3)) bounds the search.
    const double Beats = FMath::Max(4, Score.Beats.Beats.Num());
    const double PeriodSd = FMath::Max(Score.Beats.JitterS, 1e-4) * FMath::Sqrt(12.0 / (Beats * Beats * Beats));

    // The reference is the longest stem.
    Score.Reference = 0;
    for (int32 I = 1; I < Score.Stems.Num(); ++I)
    {
        if (Score.Stems[I].Frames > Score.Stems[Score.Reference].Frames)
        {
            Score.Reference = I;
        }
    }
    FStem& Ref = Score.Stems[Score.Reference];
    const int32 Available = Ref.Frames - Start;
    const int32 WholeBars = FMath::RoundToInt(Available / BarGuess);
    if (Available < BarGuess)
    {
        OutError = FString::Printf(TEXT("%s holds less than a bar (%.2f s) after its first downbeat."), *Ref.Path, BarGuess / SR);
        return false;
    }
    if (WholeBars >= 1 && FMath::Abs(Available - WholeBars * BarGuess) <= 0.01 * BarGuess)
    {
        Ref.LoopBars = WholeBars;
        Ref.LoopFrames = Available;
        Ref.bWholeFile = true;
        Ref.SeamCorrelation = 0.0;
        Ref.bSeamMeasured = false;
    }
    else
    {
        Ref.LoopBars = FMath::FloorToInt(Available / BarGuess);
        const int32 Guess = FMath::RoundToInt(Ref.LoopBars * BarGuess);
        const int32 Window = FMath::Min(FMath::RoundToInt(0.1 * SR), Ref.Frames - Start - Guess);
        const int32 Reach = FMath::Max(32, FMath::CeilToInt(3.0 * Ref.LoopBars * Score.BeatsPerBar * PeriodSd * SR));
        int32 Best = Guess;
        double BestR = -2.0;
        if (Window >= FMath::RoundToInt(0.02 * SR))
        {
            for (int32 L = Guess - Reach; L <= Guess + Reach; ++L)
            {
                double R = 0.0;
                if (L > 0 && Start + L + Window <= Ref.Frames && Correlation(Ref, Start, Start + L, Window, R))
                {
                    if (R > BestR)
                    {
                        BestR = R;
                        Best = L;
                    }
                }
            }
        }
        // The seam moves only onto audio that does repeat there; through-composed music keeps the tempo's length.
        Ref.LoopFrames = BestR >= 0.9 ? Best : Guess;
        // The correlation at the seam kept: the best one where the seam moved, else the tempo's own length's.
        double Kept = BestR;
        Ref.bSeamMeasured = BestR >= 0.9 || (Window >= FMath::RoundToInt(0.02 * SR) && Correlation(Ref, Start, Start + Guess, Window, Kept));
        Ref.SeamCorrelation = Ref.bSeamMeasured ? Kept : 0.0;
        Ref.bWholeFile = false;
    }
    Ref.StartFrame = Start;
    Score.BarFrames = double(Ref.LoopFrames) / Ref.LoopBars;

    for (int32 I = 0; I < Score.Stems.Num(); ++I)
    {
        FStem& Stem = Score.Stems[I];
        if (I == Score.Reference)
        {
            continue;
        }
        Stem.StartFrame = Start;
        const int32 Room = Stem.Frames - Start;
        if (Room < Score.BarFrames - 1.0)
        {
            OutError = FString::Printf(TEXT("%s holds less than a bar after the first downbeat."), *Stem.Path);
            return false;
        }
        Stem.LoopBars = FMath::Max(1, FMath::FloorToInt((Room + 1.0) / Score.BarFrames));
        Stem.LoopFrames = FMath::Min(Room, FMath::RoundToInt(Stem.LoopBars * Score.BarFrames));
        Stem.bWholeFile = Stem.LoopFrames == Room;
        Stem.SeamCorrelation = 0.0;
        Stem.bSeamMeasured = false;
        if (!Stem.bWholeFile)
        {
            // Measured only when at least 20 ms follow the loop's end; the correlation as found, from -1 to 1.
            const int32 Window = FMath::Min(FMath::RoundToInt(0.1 * SR), Room - Stem.LoopFrames);
            if (Window >= FMath::RoundToInt(0.02 * SR))
            {
                Stem.bSeamMeasured = Correlation(Stem, Start, Start + Stem.LoopFrames, Window, Stem.SeamCorrelation);
            }
        }
    }
    return true;
}
} // namespace McpMusicScore
