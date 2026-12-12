// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticBands.h"
#include "Math/RandomStream.h"

// What the impulse response synthesis is built from: the octave band masks it shares with its measurement, the late
// tail's Dirac sequences and the smoothing of its band gains.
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

// Mean over a window of bins that widens with time (at least 2 either side, 5% of the time after the direct sound).
TArray<double> Smoothed(const TArray<double>& Values);

// A traced energy curve's envelope, what a band's noise is weighted by: Smoothed, and none before the first bin that
// holds energy. A ray tracing's single bins scatter about the decay where few rays carry it, and a noise band whose
// weight followed that scatter bin by bin would be modulated into its neighbours' bands, which would then hear a slower
// band's decay that no correction of their own gains can take back.
TArray<double> Envelope(const TArray<double>& Values);
} // namespace McpConvolutionSynth
