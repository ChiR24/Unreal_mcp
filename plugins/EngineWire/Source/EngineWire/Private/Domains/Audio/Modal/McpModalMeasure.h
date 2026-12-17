// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Modal/McpModalSynth.h"

// What a rendered impact sound holds, mode by mode, read from the samples: past the strike the sound of a struck
// solid is a sum of exponentially damped sinusoids, so all of them are fitted at once by nonlinear least squares
// (Levenberg-Marquardt over every mode's frequency, decay, amplitude and phase; the classic damped-sinusoid estimation
// problem, cf. Golub and Pereyra's separable least squares), started from the peaks of the Hann-windowed spectrum near
// each expected mode (zero padded four times, a parabola through the log magnitudes) and the expected decays. Joint
// fitting keeps modes whose resonances overlap apart, as a damped wood plank's do, where reading one band at a time
// mixes neighbours. The fit starts once the contact pulse and the envelope's easing are over, and what the fitted modes
// leave over from there to the end of the render is reported as the share of the sound no mode explains.
namespace McpModalMeasure
{
/** What a render is read from: all its samples (the residual covers them to the end), the first frames the spectrum
 *  reads (the start of a long render), and when the strike's contact pulse ends. */
struct FSpan
{
    TConstArrayView<float> Samples;
    int32 SpectrumFrames = 0;
    double ContactS = 0.0;
};

struct FHeard
{
    bool bFound = false;
    double Hz = 0.0;
    double DecayPerS = 0.0;
    double T60 = 0.0;
    double Amplitude = 0.0; // at the first sample
    double Db = 0.0;        // re the loudest heard
};

struct FReading
{
    TArray<FHeard> Modes;      // one an expected mode
    double ResidualShare = 1.0; // energy the fitted modes leave over from FitFromS to the end, of the sound's there
    double FitFromS = 0.0, FitSeconds = 0.0, ResidualSeconds = 0.0;
    FString Unread;            // why nothing could be read (a render too short or silent past the strike); empty when read
};

FReading Measure(const FSpan& Span, double SampleRate, const TArray<McpModalSynth::FTarget>& Targets);

double PeakDb(const TArray<float>& Samples);
} // namespace McpModalMeasure

#endif
