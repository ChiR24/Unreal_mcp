// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticBands.h"
#include "Math/RandomStream.h"

// What the impulse response synthesis is built from: the octave band masks it shares with its measurement, the late
// tail's Dirac sequences and the correction of its band gains.
namespace McpConvolutionSynth
{
constexpr double PadSeconds = 0.1; // room for the masks' zero-phase tails before the transform wraps

// Every band's mask over a Size-point spectrum, band after band: amplitudes adding up to one, or (bPower) their square
// roots, whose squares add up to one.
TArray<float> Masks(int32 Size, double SampleRate, bool bPower);

/** Left in the real part, right in the imaginary part, zero padded to Size. */
void Stereo(const TArray<float>& Left, const TArray<float>& Right, int32 Size, TArray<double>& Re, TArray<double>& Im);

// One ear's Dirac sequence: Poisson arrivals at the room's reflection density from Start (s after the direct sound),
// every sample once the density passes the sample rate.
TArray<float> DiracSequence(int32 Samples, double SampleRate, double DirectSeconds, double VolumeM3, FRandomStream& Random);

// One pass of a band's gains per bin toward Target from what was Heard: by the traced over heard means over a window
// that widens with time (at least 2 bins either side, 5% of the time after the direct sound), 0.7 of it in log; or
// (bDecay) by the traced over heard energy from each bin on, so the band's Schroeder curve follows the traced one.
// Each ratio held within 1/4 to 4.
void Correct(TArray<double>& Gain, const TArray<double>& Target, const TArray<double>& Heard, bool bDecay);
} // namespace McpConvolutionSynth

#endif
