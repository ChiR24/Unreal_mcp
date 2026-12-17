// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"
#include "Foundation/Solvers/CpSat/McpCpSat.h"

// What the soundscape's parts share: levels in dB and intensity, the air grid's standing points and cells, and the
// zones a listener or a candidate spot falls in.
namespace McpSoundscape
{
inline double ToIntensity(double Db) { return FMath::Pow(10.0, Db / 10.0); }
inline double ToDb(double Intensity) { return Intensity > 1e-20 ? 10.0 * FMath::LogX(10.0, Intensity) : -200.0; }
// What is heard is judged within this much of a bound, for the float rounding between the gains the program was built
// on and the same gains read back from the placed actors.
constexpr double BandSlackDb = 0.01;
// The program counts intensities in units of a bound / Scale, rounded towards the safe side (Units), so a band or a
// quiet level it holds holds for the exact intensities too.
constexpr double Scale = 10000.0;
// The listener-candidate pairs whose gains are worked out (each an occlusion trace and the Audio Volumes' lookup) and
// the terms the program holds (a reachable pair at each of its volumes): beyond them a call is refused.
constexpr int64 MaxPairs = 4000000;
constexpr int64 MaxTerms = 4000000;

/** An intensity in units of Reference / Scale: rounded down (bUp false), so a sum that reaches a lower bound in units
 *  reaches it exactly, or up, so a sum under an upper bound in units is under it exactly; never above Cap. */
inline int64 Units(double Intensity, double Reference, bool bUp, int64 Cap)
{
    const double Exact = Scale * Intensity / Reference;
    const double Rounded = bUp ? FMath::CeilToDouble(Exact) : FMath::FloorToDouble(Exact);
    return Rounded >= double(Cap) ? Cap : int64(FMath::Max(0.0, Rounded));
}

/** The listeners of Count a rule asking for Share of them needs: the program's target and the judge's bound alike. */
inline int32 RequiredCount(double Share, int32 Count)
{
    return FMath::Clamp(FMath::CeilToInt(Share * Count - 1e-9), 0, Count);
}

/** Points standing Height above every floor of the grid, a lattice of Step cells, in the air from the floor through the
 *  cell the point is in. */
TArray<FVector> Standing(const McpAcousticRooms::FGrid& Grid, double Height, int32 Step, TArray<int32>* OutCells);

/** The grid cell a point is in, or INDEX_NONE. */
int32 CellAt(const McpAcousticRooms::FGrid& Grid, const FVector& World);

/** Per room: whether its air touches the outside air on the region's edge (the open air round a building does; a room
 *  walled off from the edge does not, however near the edge its walls stand). */
TArray<bool> OpenRooms(const McpAcousticRooms::FGrid& Grid, const McpAcousticRooms::FSegmentation& Segmentation);

/** Whether the point in Cell is outside, and its room. */
void Classify(const FSite& Site, int32 Cell, FListener& Out);

/** Whether a step between the cells A and B (at most two apart on each axis) passes only through air: every other cell
 *  of the box they span is not solid. */
bool ClearBetween(const McpAcousticRooms::FGrid& Grid, const FIntVector& A, const FIntVector& B);

/** Per air cell, the shortest way through the air to the boxes (cm), up to Reach; beyond it or walled off, MAX_flt.
 *  False with OutError when the cells next to the boxes are more than the survey reads (too many or too large boxes). */
bool NearField(const McpAcousticRooms::FGrid& Grid, const TArray<FBox>& Boxes, double Reach, TArray<float>& Out, FString& OutError);

/** Whether a listener (or a candidate spot) is in the layer's zone; Near is the layer's NearField. */
bool InZone(const FLayer& Layer, const FListener& Listener, const TArray<float>& Near);

/** A candidate emitter spot of a layer, and its amplitude at volume 1 at each listener within its reach. */
struct FCandidate
{
    int32 Layer = INDEX_NONE;
    FVector At = FVector::ZeroVector;
    TArray<TPair<int32, double>> Reach; // listener, gain
};

// The program over the candidates, built once (Plan) and solved phase by phase (Solve).
struct FProgram
{
    McpCpSat::FModel M;
    TArray<TArray<int32>> X;       // per candidate, per volume
    TArray<TArray<int32>> Covered; // per layer, per listener: the band holds (INDEX_NONE outside its zone)
    McpCpSat::FExpr Target, Coverage, Leaks, Count;
};

struct FPlanned
{
    TArray<FCandidate> Spots;
    FProgram P;
};

/** Every layer's candidate spots, with their gains by the engine's rules; INVALID_ARGUMENT, before the gains are worked
 *  out, past 4000 spots or MaxPairs spot-listener pairs, and after, past MaxTerms terms of the program. */
bool Candidates(UWorld* World, const FOptions& Options, const FSite& Site, TArray<FCandidate>& Out, FString& OutError, FString& OutCode);

/** Listeners of each layer's zone in its band, by the gains the program was built on, for the chosen volume of each
 *  candidate (INDEX_NONE: silent). */
TArray<int32> PredictCovered(const FOptions& Options, const FSite& Site, const TArray<FCandidate>& Candidates, const TArray<int32>& Chosen);
} // namespace McpSoundscape
