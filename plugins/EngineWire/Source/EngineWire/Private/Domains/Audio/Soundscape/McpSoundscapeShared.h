// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"

// What the soundscape's parts share: levels in dB and intensity, the air grid's standing points and cells, and the
// zones a listener or a candidate spot falls in.
namespace McpSoundscape
{
inline double ToIntensity(double Db) { return FMath::Pow(10.0, Db / 10.0); }
inline double ToDb(double Intensity) { return Intensity > 1e-20 ? 10.0 * FMath::LogX(10.0, Intensity) : -200.0; }
// The program rounds intensities to thousandths of the band floor; a level this close to the band counts as in it.
constexpr double BandSlackDb = 0.01;

/** Points standing Height above every floor of the grid, a lattice of Step cells, in the air all the way up. */
TArray<FVector> Standing(const McpAcousticRooms::FGrid& Grid, double Height, int32 Step, TArray<int32>* OutCells);

/** The grid cell a point is in, or INDEX_NONE. */
int32 CellAt(const McpAcousticRooms::FGrid& Grid, const FVector& World);

/** Whether the point in Cell is outside, and its room. */
void Classify(const McpAcousticRooms::FGrid& Grid, const McpAcousticRooms::FSegmentation& Segmentation, int32 Cell, FListener& Out);

/** Per air cell, the shortest way through the air to the boxes (cm), up to Reach; beyond it or walled off, MAX_flt. */
TArray<float> NearField(const McpAcousticRooms::FGrid& Grid, const TArray<FBox>& Boxes, double Reach);

/** Whether a listener (or a candidate spot) is in the layer's zone; Near is the layer's NearField. */
bool InZone(const FLayer& Layer, const FListener& Listener, const TArray<float>& Near);

/** A candidate emitter spot of a layer, and its amplitude at volume 1 at each listener within its reach. */
struct FCandidate
{
    int32 Layer = INDEX_NONE;
    FVector At = FVector::ZeroVector;
    TArray<TPair<int32, double>> Reach; // listener, gain
};

/** Every layer's candidate spots, with their gains by the engine's rules. */
bool Candidates(UWorld* World, const FOptions& Options, const FSite& Site, TArray<FCandidate>& Out, FString& OutError, FString& OutCode);

/** Listeners of each layer's zone in its band, by the gains the program was built on, for the chosen volume of each
 *  candidate (INDEX_NONE: silent). */
TArray<int32> PredictCovered(const FOptions& Options, const FSite& Site, const TArray<FCandidate>& Candidates, const TArray<int32>& Chosen);
} // namespace McpSoundscape
