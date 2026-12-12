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
    // layer's anchors (their tops and a lattice over them, over the part of each anchor inside the region), snapped up
    // out of solid cells; a spot that ends outside the region or still in a solid cell is not a candidate.
    const FBox Region = FBox(FVector(0.0), FVector(Grid.Size) * Grid.Cell).TransformBy(Grid.Frame);
    const int32 CandidateStep = FMath::Max(1, FMath::RoundToInt(Options.CandidateSpacingCm / Grid.Cell));
    const TArray<FVector> Lattice = Standing(Grid, Options.EmitterHeightCm, CandidateStep, nullptr);
    int32 OnAnchors = 0;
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
                Classify(Site, CellAt(Grid, At), Probe);
                if (InZone(Layer, Probe, Site.Near[L]))
                {
                    Out.Add({L, At, {}});
                }
            }
        }
        else
        {
            for (const FBox& Anchor : Site.AnchorBoxes[L])
            {
                const FBox Box = Anchor.Overlap(Region);
                if (!Box.IsValid)
                {
                    continue;
                }
                const int32 NX = FMath::Clamp(FMath::FloorToInt(Box.GetSize().X / Options.CandidateSpacingCm) + 1, 1, 3);
                const int32 NY = FMath::Clamp(FMath::FloorToInt(Box.GetSize().Y / Options.CandidateSpacingCm) + 1, 1, 3);
                for (int32 IY = 0; IY < NY; ++IY)
                {
                    for (int32 IX = 0; IX < NX; ++IX)
                    {
                        FVector At(FMath::Lerp(Box.Min.X, Box.Max.X, (IX + 0.5) / NX), FMath::Lerp(Box.Min.Y, Box.Max.Y, (IY + 0.5) / NY), Anchor.Max.Z + 50.0);
                        int32 Cell = CellAt(Grid, At);
                        for (int32 Lift = 0; Cell != INDEX_NONE && Grid.Cells[Cell] == McpAcousticRooms::ECell::Solid && Lift < 8; ++Lift)
                        {
                            At.Z += Grid.Cell;
                            Cell = CellAt(Grid, At);
                        }
                        if (Cell != INDEX_NONE && Grid.Cells[Cell] != McpAcousticRooms::ECell::Solid)
                        {
                            Out.Add({L, At, {}});
                            ++OnAnchors;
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
    if (Out.Num() > 4000) // mcp-cap: input the call is refused; nothing is cut
    {
        // Every anchor gives at least one spot whatever the spacing: past the limit on anchors alone, only fewer
        // anchors (a narrower match or region) help.
        OutError = OnAnchors > 4000
            ? FString::Printf(TEXT("%d candidate spots, %d of them on anchors: narrow the layers' anchors or the region."), Out.Num(), OnAnchors)
            : FString::Printf(TEXT("%d candidate spots (%d of them on anchors): give a larger candidateSpacing."), Out.Num(), OnAnchors);
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    if (int64(Out.Num()) * Site.Listeners.Num() > MaxPairs) // mcp-cap: input the call is refused before any gain is worked out
    {
        OutError = FString::Printf(TEXT("%d candidate spots at %d listeners are more pairs than %lld: give a larger candidateSpacing or listenerSpacing, or a smaller region."),
            Out.Num(), Site.Listeners.Num(), static_cast<int64>(MaxPairs));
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
    // The program holds a term for each spot in reach of a listener at each of its layer's volumes.
    int64 Terms = 0;
    for (const FCandidate& Spot : Out)
    {
        Terms += int64(Spot.Reach.Num()) * Options.Layers[Spot.Layer].Volumes.Num();
    }
    if (Terms > MaxTerms) // mcp-cap: input the call is refused before the program is built
    {
        OutError = FString::Printf(TEXT("The program would hold %lld emitter-listener terms (each spot in reach of a listener, at each volume), more than %lld: give fewer volumes, a larger candidateSpacing or listenerSpacing, or a smaller region."),
                                   static_cast<int64>(Terms), static_cast<int64>(MaxTerms));
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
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
