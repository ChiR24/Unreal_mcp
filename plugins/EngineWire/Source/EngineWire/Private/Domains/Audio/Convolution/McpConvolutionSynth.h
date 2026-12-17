// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticTrace.h"

// A room's stereo impulse response synthesized from its traced response, the way geometric-acoustics auralization does
// (Vorlander, Auralization, 2nd ed. ch. 11; Kuttruff, Room Acoustics, 6th ed. ch. 9): time zero is the direct sound,
// which the dry path plays, so only reflections are in it. Each image source is a Dirac at its delay carrying the
// square root of its energy in each octave band, panned by where it arrives from (equal power, listener facing +X, +Y
// to the right). The ray-traced part is a Dirac sequence with Poisson arrivals at the density a room of volume V has
// (dN/dt = 4 pi c^3 t^2 / V), random signs, one sequence per ear so the two decorrelate, split into the six bands and
// weighted per 1 ms bin by the energy the tracing found there as that band reads it (BandSmear; weights interpolated
// between bin centres): a tracing's single bins scatter about the decay where few rays carry it, and a band weighted
// by them one by one would be modulated into its neighbours' bands, while a mean over a longer window would fill the
// decay's gaps and move its late arrivals, on which the T30 of a decay few rays carry turns; each ear's share follows
// the energy arriving from its side.
//
// The bands are zero-phase spectral masks that add up to one (raised-cosine crossovers a sixth of an octave either
// side of each band edge; the lowest band reaches down to 0 Hz and the highest up to Nyquist), so a Dirac with equal
// energy in every band stays a Dirac and neighbouring bands hardly overlap. Coherent sums (image sources close in time
// at low frequency) and the crossovers still move a band's measured energy off the traced one, so the response is then
// measured as it will be judged (BandCurves) and each band's gains corrected toward the traced energy as the bands
// can hear it (BandSmear), bin by bin over a window that widens with time (5% of it, at least 2 bins either side);
// 5 passes, each by 0.7 of the ratio in log; then 3 passes toward each band's Schroeder curve, each bin's gains by
// the traced over heard energy from that bin on (a band's noise carries its energy unevenly by chance, and the decay
// times are read from that curve); and last each synthesis band's gains scaled by its measured band's traced over
// heard total: an approximate correction, since a synthesis band also reaches its neighbours' measured
// bands through the crossovers, and the bake measures the result as it is judged. Energies are over
// the direct sound's 1 m from the source, so the IR played at unit gain is the room's reflected sound against the dry
// sound at 1 m.
namespace McpConvolutionSynth
{
struct FSettings
{
    double SampleRate = 48000.0;
    double VolumeM3 = 100.0;      // for the reflection density
    double MaxSeconds = 10.0;     // the IR ends where the tracing does, at most this
    uint32 Seed = 7;
    int32 Passes = 5;             // measure-and-correct passes
    int32 DecayPasses = 3;        // then passes toward each band's Schroeder curve
};

struct FImpulse
{
    TArray<float> Left, Right;
    double SampleRate = 48000.0;
};

/** The IR a listener hears: early reflections from Early (its image sources), the late part averaged over Responses. */
FImpulse Synthesize(const McpAcousticTrace::FResponse& Early, const TArray<McpAcousticTrace::FResponse>& Responses, const FSettings& Settings);

/**
 * Each ear's energy per octave band per bin of PerBin samples, over what a unit Dirac carries in that band. The bands are
 * the power-complementary partner of the synthesis masks (their square roots), so together they hold all the energy.
 */
void BandCurves(const TArray<float>& Left, const TArray<float>& Right, double SampleRate, int32 PerBin, TArray<McpAcoustic::FBands>& OutLeft,
                TArray<McpAcoustic::FBands>& OutRight);

/**
 * A traced energy curve (bins of PerBin samples) as the bands read it: each band's energy spread in time as a
 * synthesis band heard through its analysis band spreads an arrival, so a curve the bands cannot follow (single-bin
 * ray hits late in a decay) is compared as it can be heard.
 */
void BandSmear(TArray<McpAcoustic::FBands>& Curve, double SampleRate, int32 PerBin);
} // namespace McpConvolutionSynth

#endif
