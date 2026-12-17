// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticTrace.h"

class UAudioImpulseResponse;
class USubmixEffectConvolutionReverbPreset;

// What the engine's convolution reverb plays, heard offline the way a submix plays it, and the room measures it is
// judged by. Play makes the preset's own submix effect (FSubmixEffectConvolutionReverb), set up and run block by block
// as the audio mixer runs a submix's effect chain, on a unit source panned to the middle (equal power into the two
// channels a stereo submix gets). Measure reads a stereo response as the room's reflected
// sound is read: per octave band (McpConvolutionSynth::BandCurves), energy per 1 ms bin, then T30, EDT and C80 (ISO 3382-1) from its own Schroeder
// curve, the mid-band level, the onset (the first bin of the unfiltered response within 20 dB of its largest, ISO 3382-1 A.3.4), and the early interaural
// cross-correlation IACC_E (0-80 ms, lags within 1 ms, ISO 3382-1 annex).
namespace McpConvolutionPlay
{
struct FMeasure
{
    McpAcoustic::FBands T30, Edt, C80;
    bool bT30[McpAcoustic::Bands] = {false, false, false, false, false, false};
    TArray<double> Decay[McpAcoustic::Bands]; // each band's Schroeder curve, dB re its total, per bin
    double BinSeconds = 0.001;
    double LevelDb = 0.0;       // mid-band energy (500 Hz, 1 kHz) over the direct sound's 1 m from the source
    double OnsetMs = 0.0;
    double Iacc = 0.0;
};

/** Whether an audio device runs, which the engine's convolution needs; false with OutError when none does. */
bool HasDevice(FString& OutError);

/** The engine's convolution of a middle-panned unit impulse through Preset (with its impulse response). */
bool Play(const USubmixEffectConvolutionReverbPreset& Preset, TArray<float>& OutLeft, TArray<float>& OutRight, double& OutSampleRate, FString& OutError);

/** Measures a stereo response whose time zero is the direct sound. */
FMeasure Measure(const TArray<float>& Left, const TArray<float>& Right, double SampleRate);

/**
 * Played's T30 read over the span Room's was read over (where Room's Schroeder curve is from -5 to -35 dB): the
 * least squares slope of Played's curve over those times, as 60 dB; 0 in a band with fewer than 3 bins to read. A
 * decay few rays carry can level off near -35 dB (a gap before a late arrival), where a curve hardly higher ends its
 * own span much later and reads a much longer T30 though it decays alike; read over the same span it does not.
 */
McpAcoustic::FBands T30Over(const FMeasure& Played, const FMeasure& Room);

/** The same measures for a room's traced reflections (no direct sound), energies over the direct sound at 1 m, as the
 *  bands of a response at SampleRate hear them (McpConvolutionSynth::BandSmear). */
FMeasure MeasureTraced(const TArray<McpAcousticTrace::FResponse>& Responses, double SampleRate = 48000.0);
} // namespace McpConvolutionPlay

#endif
