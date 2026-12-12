// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticBands.h"

// Geometric room acoustics in octave bands, the hybrid method of room acoustics software (Vorlander 1989; Schroder,
// RAVEN 2011). Early specular reflections come from image sources (Allen and Berkley 1979) found the way ray-traced
// image source detection does: the plane sequences rays from the source meet are candidates, and each image is kept
// only when its path traced back from the receiver meets those very planes and reaches the source unblocked. The rest
// of the response is stochastic ray tracing: rays leave the source, lose (1 - absorption) of each band at every
// surface and the air's ISO 9613-1 share over every centimetre, scatter by Lambert's law with the surface's scattering
// share, and are counted by sphere receivers (energy times chord over the mean chord 4r/3) on the legs that follow a
// specular reflection. The scattered share of every reflection reaches the receivers by diffuse rain (Heinz 1993;
// Schroder 2011, 5.3): what a Lambert surface sends into a receiver's solid angle it can see, cos theta / pi of it,
// at the time of the path through that point, so the late response is dense even where few rays pass a receiver; a
// leg after a diffuse reflection is not counted again. A ray still on a purely specular path of an order the image
// sources cover is not counted again either. The energy-time curve per band gives the ISO 3382-1 parameters through
// Schroeder's backward integral.
namespace McpAcousticTrace
{
struct FHit
{
    double Distance = 0.0;                  // cm
    FVector Normal = FVector::ZeroVector;   // facing back along the ray
    int32 Surface = 0;                      // index into the surfaces passed to Run
};

/** First surface along a ray within MaxDistance cm. Called from worker threads. */
using FTrace = TFunction<bool(const FVector& From, const FVector& Direction, double MaxDistance, FHit& Out)>;

struct FSettings
{
    int32 Rays = 4000;
    int32 ImageOrder = 2;          // image sources up to this order (0 turns them off)
    double MaxSeconds = 20.0;
    double ReceiverRadius = 50.0;  // cm
    double Reach = 10000.0;        // cm a ray may fly before it counts as gone (open sky, a far doorway)
    double TemperatureC = 20.0;
    double HumidityPct = 50.0;
    double BinSeconds = 0.001;
    uint32 Seed = 1;
};

struct FReflection
{
    double Seconds = 0.0;
    McpAcoustic::FBands Energy;
    int32 Order = 0;
    FVector Arrival = FVector::ZeroVector; // unit direction the reflection comes from, seen by the receiver
};

struct FResponse
{
    double DirectSeconds = 0.0;
    bool bDirectHeard = false;
    McpAcoustic::FBands DirectEnergy;
    double DirectAtMetre = 0.0;            // the energy the direct sound carries 1 m from the source (no air loss)
    TArray<FReflection> Images;            // specular reflections from image sources
    TArray<McpAcoustic::FBands> Late;      // ray-traced energy per time bin
    TArray<McpAcoustic::FBands> LateLeft;  // the same split by side: energy arriving from the receiver's -Y (left) half
    double BinSeconds = 0.001;
    McpAcoustic::FBands Escaped;           // energy share that flew out (no surface within reach)
    double MeanFreePathCm = 0.0;
    int32 Segments = 0;
};

/** The energy-time curve of a response per bin: direct, image sources and the ray-traced part together. */
TArray<McpAcoustic::FBands> EnergyTime(const FResponse& Response);

/** ISO 3382-1 parameters from an energy-time curve (BinSeconds apart, direct sound at DirectSeconds). */
struct FParameters
{
    McpAcoustic::FBands Edt, T20, T30, C50, C80, D50, Ts;
    bool bT30[McpAcoustic::Bands] = {false, false, false, false, false, false};
};
FParameters Parameters(const TArray<McpAcoustic::FBands>& Curve, double BinSeconds, double DirectSeconds);

/** A Schroeder curve's level past its last energy: nothing is left there to measure. */
constexpr double ExhaustedDb = -400.0;

/** C50 and C80 when nothing arrives in the early window (the negative bound) or after it (the positive one), dB. */
constexpr double ClarityBoundDb = 99.0;

/** Decay time by linear regression of a Schroeder curve (dB) between From and To dB below its start, scaled to 60 dB;
 *  unset when the curve does not fall that far while it still holds energy (its end, ExhaustedDb, is no crossing). */
TOptional<double> DecayTime(const TArray<double>& SchroederDb, double BinSeconds, double FromDb, double ToDb);

/** Schroeder's backward integral of one band, in dB re its total; ExhaustedDb past its last energy. */
TArray<double> Schroeder(const TArray<double>& Energy);

/** Clarity (C50, C80): the early energy over what comes after, dB; -ClarityBoundDb when none is early, ClarityBoundDb
 *  when all of it is. */
double Clarity(double Early, double Total);

/** The responses at each receiver to an omnidirectional source; the listener's facing is +X for LateLeft. */
TArray<FResponse> Run(const TArray<McpAcoustic::FSurface>& Surfaces, const FTrace& Trace, const FVector& Source,
                      const TArray<FVector>& Receivers, const FSettings& Settings);
} // namespace McpAcousticTrace
