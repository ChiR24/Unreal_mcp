// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpBeatParts.h"

namespace McpBeatTrack
{
void Downbeats(const TArray<double>& Mel, const TArray<double>& Low, double FrameRate, const FGrid& Grid, const FOptions& Options, FBeats& Out)
{
    const int32 T = Low.Num();
    // The bar's first beat (Davies and Plumbley 2006, "A spectral difference approach to downbeat extraction"): the
    // spectrum averaged over each beat changes most from the beat before at the bar line, where chords and bass move;
    // the beat phase with the largest mean symmetric Kullback-Leibler divergence there wins, here with the low-frequency
    // onset at the beats (the kick's accent) added, each scaled by its mean over the phases.
    const int32 PerBar = FMath::Max(1, Options.BeatsPerBar);
    TArray<double> Change, Accent, Count;
    Change.Init(0.0, PerBar);
    Accent.Init(0.0, PerBar);
    Count.Init(0.0, PerBar);
    TArray<double> Previous;
    for (int32 I = 0; I < Grid.K.Num(); ++I)
    {
        const int32 From = FMath::Clamp(FMath::RoundToInt((Grid.A + Grid.P * Grid.K[I]) * FrameRate), 0, T - 1);
        const int32 To = FMath::Clamp(FMath::RoundToInt((Grid.A + Grid.P * (Grid.K[I] + 1.0)) * FrameRate), From + 1, T);
        TArray<double> Spectrum;
        Spectrum.Init(1e-9, MelBands);
        double Total = 0.0;
        for (int32 F = From; F < To; ++F)
        {
            for (int32 B = 0; B < MelBands; ++B)
            {
                const double Magnitude = FMath::Pow(10.0, Mel[F * MelBands + B] / 20.0);
                Spectrum[B] += Magnitude;
                Total += Magnitude;
            }
        }
        for (double& V : Spectrum)
        {
            V /= FMath::Max(Total, 1e-300);
        }
        double Peak = 0.0;
        for (int32 D = -2; D <= 2; ++D)
        {
            if (From + D >= 0 && From + D < T)
            {
                Peak = FMath::Max(Peak, Low[From + D]);
            }
        }
        const int32 Phase = int32(Grid.K[I]) % PerBar;
        // A skipped beat leaves no previous spectrum to compare with.
        if (Previous.Num() == MelBands && I > 0 && Grid.K[I] - Grid.K[I - 1] == 1.0)
        {
            double Divergence = 0.0;
            for (int32 B = 0; B < MelBands; ++B)
            {
                Divergence += (Spectrum[B] - Previous[B]) * FMath::Loge(Spectrum[B] / Previous[B]);
            }
            Change[Phase] += Divergence;
            Accent[Phase] += Peak;
            Count[Phase] += 1.0;
        }
        Previous = MoveTemp(Spectrum);
    }
    double ChangeMean = 0.0, AccentMean = 0.0;
    for (int32 Each = 0; Each < PerBar; ++Each)
    {
        Change[Each] = Count[Each] > 0 ? Change[Each] / Count[Each] : 0.0;
        Accent[Each] = Count[Each] > 0 ? FMath::Max(0.0, Accent[Each] / Count[Each]) : 0.0;
        ChangeMean += Change[Each] / PerBar;
        AccentMean += Accent[Each] / PerBar;
    }
    int32 Phase = 0;
    double Best = -1.0, Second = -1.0;
    for (int32 Each = 0; Each < PerBar; ++Each)
    {
        const double Weight = (ChangeMean > 0.0 ? Change[Each] / ChangeMean : 0.0) + (AccentMean > 0.0 ? Accent[Each] / AccentMean : 0.0);
        if (Weight > Best)
        {
            Second = Best;
            Best = Weight;
            Phase = Each;
        }
        else if (Weight > Second)
        {
            Second = Weight;
        }
    }
    Out.DownbeatPhase = Phase;
    // One beat a bar has one phase to pick; with more, a phase stands out only on evidence (no cue on any: none).
    Out.DownbeatContrast = PerBar <= 1 ? 1.0 : Best > 0.0 ? FMath::Clamp((Best - FMath::Max(Second, 0.0)) / Best, 0.0, 1.0) : 0.0;
    double First = Grid.A + Grid.P * Phase;
    while (First - PerBar * Grid.P >= -0.5 / FrameRate)
    {
        First -= PerBar * Grid.P;
    }
    Out.FirstDownbeatS = FMath::Max(0.0, First);
    for (int32 I = 0; I < Grid.K.Num(); ++I)
    {
        if ((int32(Grid.K[I]) - Phase) % PerBar == 0)
        {
            Out.Downbeats.Add(Grid.A + Grid.P * Grid.K[I]);
        }
    }
}
} // namespace McpBeatTrack
