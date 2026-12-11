// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticBands.h"

// A room's traced response turned into the engine's Reverb Effect by measurement, not by reading its parameters as
// physical units: the engine's reverb (the audio mixer's FSubmixEffectReverb, the plate reverb an Audio Volume drives)
// is run here on an impulse, its output split into octave bands and read the way the room was (Schroeder T30, early
// and late energy), and each parameter is bisected until what the engine plays matches the room. The plate's loop
// (Audio::FLateReflectionsPlate) low-passes by its damping and also scales every band by one minus it, then by one
// minus its decay: so damping (DecayHFRatio) shortens the high bands most and every band some, and DecayTime only
// broadband. Each round takes the most damping whose high over mid T30 is still at or above the room's with DecayTime
// still reaching the mid-band T30 (an outer bisection over an inner one), then AirAbsorptionGainHF (the input's
// low-pass) to the late high-band level, GainHF (the early part's bandwidth) to the early high-band level,
// ReflectionsGain, then Gain (the late level) when the early part is already at its loudest, to the early over late
// energy, and DecayTime again, until every reading is in tolerance. What the plate cannot reach is said in the notes.
// Delays are the room's own (first reflection after the direct sound; the late part from the perceptual mixing time
// 20 V/S + 12 ms, Lindau et al. 2012). The wet level is the room's reflected energy over the direct sound's 1 m from
// the source, at a full reverb send: it scales exactly as volume squared.
namespace McpAcousticReverb
{
struct FTarget
{
    double T30Mid = 1.0;           // s, 500 Hz-1 kHz
    double T30HighRatio = 1.0;     // T30 at 2-4 kHz over T30Mid
    double LateHighRatio = 1.0;    // late energy at 2-4 kHz over 500 Hz-1 kHz
    double EarlyLateDb = 0.0;      // reflected energy before the mixing time over after it, dB (mid bands)
    double EarlyHighRatio = 1.0;   // early energy at 2-4 kHz over 500 Hz-1 kHz
    double ReflectionsDelay = 0.01;// s after the direct sound
    double MixingTime = 0.05;      // s after the direct sound
    double WetOverDry = 1.0;       // reflected energy over the direct sound's 1 m from the source, mid bands
    bool bHighRead = true;         // the room's 2-4 kHz T30 were measured, not estimated from T20
};

struct FParams
{
    float DecayTime = 1.49f, DecayHFRatio = 0.1f, AirAbsorptionGainHF = 0.994f, ReflectionsGain = 0.05f, GainHF = 0.89f;
    float ReflectionsDelay = 0.007f, LateDelay = 0.011f, Gain = 1.0f, LateGain = 1.26f, Density = 1.0f, Diffusion = 1.0f;
    float Volume = 1.0f;           // the Audio Volume's reverb volume (the engine's wet level)
    bool bBypassEarlyReflections = false, bBypassLateReflections = false; // a fit plays both; an authored effect may not
};

/** How close each reading of the fit must come to the room's: mid-band T30 and high over mid T30 as a share of the
 *  room's, early over late energy and the early and late high over mid energy in dB. */
struct FTolerance
{
    double T30Mid = 0.02, T30HighRatio = 0.05, EarlyLateDb = 1.0, HighEnergyDb = 1.0;
};
inline constexpr FTolerance SolveTolerance{};

/** What the engine's reverb plays for these parameters, read as the room's response is. */
struct FHeard
{
    McpAcoustic::FBands T30;
    double T30Mid = 0.0, T30HighRatio = 0.0, LateHighRatio = 0.0, EarlyLateDb = 0.0, EarlyHighRatio = 0.0;
    double WetEnergy = 0.0;        // mid-band energy of the wet output for a unit impulse at volume 1
    bool bDecayRead = false;       // both mid bands read a decay: a T30, or a T20 estimate where one fell only 25 dB
    bool bT30Read = false;         // both mid bands' T30 measured (-5 to -35 dB), never an estimate
    bool bHighRead = false;        // both 2-4 kHz bands' T30 measured
};

/** Runs the engine's reverb on an impulse (stereo, SampleRate) and reads its response from at most MaxSeconds of it
 *  (the last block the engine runs is cut to that); MixingTime splits early and late. A band whose decay did not fall
 *  35 dB in that time reads a T20 estimate (bT30Read or bHighRead false) or, under 25 dB, nothing (bDecayRead false). */
FHeard Listen(const FParams& Params, double MixingTime, double SampleRate = 48000.0, double MaxSeconds = 25.0);

/** The engine parameters whose response matches Target; OutHeard is what they play; OutNotes names any limit hit and
 *  every reading still outside its tolerance (SolveTolerance) after the last round. */
FParams Solve(const FTarget& Target, FHeard& OutHeard, TArray<FString>& OutNotes);
} // namespace McpAcousticReverb
