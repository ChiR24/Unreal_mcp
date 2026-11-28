// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "Async/ParallelFor.h"
#include "Engine/World.h"

namespace McpSoundscape
{
bool Candidates(UWorld* World, const FOptions& Options, const FSite& Site, TArray<FCandidate>& Out, FString& OutError, FString& OutCode)
{
    const McpAcousticRooms::FGrid& Grid = Site.Air.Grid;
    // Candidate spots per layer: in the air at the emitter height over the floors (a lattice), or on and above the
    // layer's anchors (their tops and a lattice over them), snapped up out of solid cells.
    const int32 CandidateStep = FMath::Max(1, FMath::RoundToInt(Options.CandidateSpacingCm / Grid.Cell));
    const TArray<FVector> Lattice = Standing(Grid, Options.EmitterHeightCm, CandidateStep, nullptr);
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        const int32 Before = Out.Num();
        if (Layer.AnchorMatch.IsEmpty())
        {
            for (const FVector& At : Lattice)
            {
                FListener Probe;
                Probe.At = At;
                Classify(Grid, Site.Air.Segmentation, CellAt(Grid, At), Probe);
                if (InZone(Layer, Probe, Site.Near[L]))
                {
                    Out.Add({L, At, {}});
                }
            }
        }
        else
        {
            for (const FBox& Box : Site.AnchorBoxes[L])
            {
                const int32 NX = FMath::Clamp(FMath::FloorToInt(Box.GetSize().X / Options.CandidateSpacingCm) + 1, 1, 3);
                const int32 NY = FMath::Clamp(FMath::FloorToInt(Box.GetSize().Y / Options.CandidateSpacingCm) + 1, 1, 3);
                for (int32 IY = 0; IY < NY; ++IY)
                {
                    for (int32 IX = 0; IX < NX; ++IX)
                    {
                        FVector At(FMath::Lerp(Box.Min.X, Box.Max.X, (IX + 0.5) / NX), FMath::Lerp(Box.Min.Y, Box.Max.Y, (IY + 0.5) / NY), Box.Max.Z + 50.0);
                        int32 Cell = CellAt(Grid, At);
                        for (int32 Lift = 0; Cell != INDEX_NONE && Grid.Cells[Cell] == McpAcousticRooms::ECell::Solid && Lift < 8; ++Lift)
                        {
                            At.Z += Grid.Cell;
                            Cell = CellAt(Grid, At);
                        }
                        if (Cell == INDEX_NONE || Grid.Cells[Cell] != McpAcousticRooms::ECell::Solid)
                        {
                            Out.Add({L, At, {}});
                        }
                    }
                }
            }
        }
        if (Out.Num() == Before)
        {
            OutError = FString::Printf(TEXT("Layer %s has no candidate spot in its zone."), *Layer.Name);
            OutCode = TEXT("NO_CANDIDATES");
            return false;
        }
    }
    if (Out.Num() > 4000)
    {
        OutError = FString::Printf(TEXT("%d candidate spots: give a larger candidateSpacing."), Out.Num());
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }

    // Gains of every candidate at every listener (volume 1), by the engine's rules.
    TArray<FSoundAttenuationSettings> Settings;
    for (const FLayer& Layer : Options.Layers)
    {
        Settings.Add(Attenuation(Layer));
    }
    ParallelFor(Out.Num(), [&](int32 C)
    {
        FVoice Voice;
        Voice.Layer = Out[C].Layer;
        Voice.At = Out[C].At;
        Voice.Settings = Settings[Voice.Layer];
        Voice.bInterior = Options.Layers[Voice.Layer].bAmbientZones;
        Voice.Spectrum = Options.Layers[Voice.Layer].Spectrum;
        Voice.SpectrumRate = Options.Layers[Voice.Layer].SpectrumRate;
        for (int32 S = 0; S < Site.Listeners.Num(); ++S)
        {
            double G = 0.0;
            if (Gain(World, Voice, Site.Listeners[S].At, G))
            {
                Out[C].Reach.Add({S, G});
            }
        }
    });
    return true;
}

TArray<int32> PredictCovered(const FOptions& Options, const FSite& Site, const TArray<FCandidate>& Candidates, const TArray<int32>& Chosen)
{
    // What the program predicts each listener hears of the chosen emitters, from the gains it was built on (a listener
    // within its band counts whether or not the solver's last solution raised its literal).
    const int32 NL = Options.Layers.Num(), NS = Site.Listeners.Num();
    TArray<TArray<double>> Intensity;
    Intensity.SetNum(NL);
    for (int32 L = 0; L < NL; ++L)
    {
        Intensity[L].Init(0.0, NS);
    }
    for (int32 C = 0; C < Candidates.Num(); ++C)
    {
        if (Chosen[C] == INDEX_NONE)
        {
            continue;
        }
        const double Volume = Options.Layers[Candidates[C].Layer].Volumes[Chosen[C]];
        for (const TPair<int32, double>& Reached : Candidates[C].Reach)
        {
            Intensity[Candidates[C].Layer][Reached.Key] += FMath::Square(Volume * Reached.Value);
        }
    }
    TArray<int32> Covered;
    Covered.Init(0, NL);
    for (int32 L = 0; L < NL; ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        for (int32 S = 0; S < NS; ++S)
        {
            const double Db = ToDb(Intensity[L][S]);
            Covered[L] += Site.InZone[L][S] && Db >= Layer.MinDb - BandSlackDb && Db <= Layer.MaxDb + BandSlackDb ? 1 : 0;
        }
    }
    return Covered;
}
} // namespace McpSoundscape
