// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"

// What a struck solid sounds like, from its vibration modes (van den Doel and Pai 1998; O'Brien, Shen and Gatchalian
// 2002): the hammer is a force pulse, a half sine over the contact time as given (contactMs; a fixed pulse, not a Hertz
// contact law, which would take its length from the impact speed and the stiffnesses), and it drives every mode by the
// mode's displacement along the strike at the struck node times the pulse's spectrum at the mode's frequency
// (ContactSpectrum); each mode rings at its frequency, decaying at pi f eta for the material's loss factor,
// and radiates by the power of its surface normal velocity over the body's exposed voxel faces times the radiation
// efficiency of a pulsating sphere of the body's own surface area, (ka)^2 / (1 + (ka)^2). Modes within 0.1% of one
// another (a symmetric body's degenerate pairs) are one resonator, their powers summed.
//
// Each mode is played by the engine's own biquad band pass (the MetaSound "Biquad Filter" node runs Audio::FBiquadFilter),
// so its bandwidth is found here on that very filter, by bisection against the decay measured from its impulse
// response (its float coefficients make the plain formula miss slow decays), and its gain from the same response and
// the graph's pulse (an AD envelope, a triangle of the contact time: PulseSpectrum), so that it rings at the level the
// half sine gives it.
namespace McpModalSynth
{
struct FStrike
{
    FVector PointCm = FVector::ZeroVector; // in the voxelized (scaled mesh) space
    FVector Direction = FVector(0, 0, -1);  // the hammer's motion
    double ContactMs = 0.5;
};

struct FTarget
{
    double Hz = 0.0;
    double DecayPerS = 0.0;  // amplitude, 1/s
    double T60 = 0.0;
    double Amplitude = 0.0;  // relative, loudest 1
    double Db = 0.0;         // re the loudest
    double Coupling = 0.0;   // |phi . strike| at the struck node
    double Efficiency = 0.0; // radiation efficiency
    int32 Merged = 1;        // FEM modes this resonator plays
};

struct FResonator
{
    float Hz = 0.f;
    float Bandwidth = 0.f; // octaves
    float Gain = 0.f;      // after the pulse and the band pass
    double ImpulseAmplitude = 0.0; // the band pass's ring per unit impulse
};

struct FBank
{
    TArray<FTarget> Targets;
    TArray<FResonator> Resonators;
    double ContactS = 0.0;
    double Seconds = 0.0;  // how long the sound lasts: the contact pulse, then the slowest mode 60 dB down
    double SampleRate = 48000.0;
    int32 StrikeNode = INDEX_NONE;
    FVector StrikeAtCm = FVector::ZeroVector; // the node struck
    int32 Dropped = 0;     // modes over the band pass's top frequency or 60 dB below the loudest
    bool bCapped = false;  // some mode's decay was shortened to maxSeconds
};

bool Model(const McpModalVoxels::FShape& Shape, const McpModalFem::FResult& Fem, const McpModalFem::FMaterial& Material, const FStrike& Strike,
           double MaxSeconds, double SampleRate, FBank& Out, FString& OutError);

/** Bandwidths and gains on the engine's biquad, for an excitation that is the contact pulse of the bank; false when a
 *  mode cannot be played (OutError, when given, says which): the band pass cannot ring at its decay (within 5%, half
 *  what the decay rule allows), or the pulse leaves it no finite, nonzero gain. */
bool Calibrate(FBank& Bank, FString* OutError = nullptr);

/** The ring a triangle pulse of the contact time leaves on a mode decaying at DecayPerS, per unit impulse ring. */
double PulseSpectrum(double Hz, double ContactS, double SampleRate, double DecayPerS);

/** The half-sine contact force's spectrum magnitude (per unit peak force, s). */
double ContactSpectrum(double Hz, double ContactS);
} // namespace McpModalSynth

#endif
