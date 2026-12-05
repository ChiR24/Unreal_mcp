// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Programme loudness as EBU R128 and ITU-R BS.1770-4 define it, written from libebur128's design (MIT): each channel
// K-weighted (a high shelf and a high pass, here one fourth-order filter), its mean square taken over 400 ms blocks every
// 100 ms, the blocks gated at -70 LUFS and then at 10 LU under the mean of those left.
namespace McpLoudness
{
/** Integrated loudness in LUFS of interleaved samples (-1 to 1); unset when no block clears the -70 LUFS gate (silence,
 *  or under 400 ms of sound). Channels in the engine's order: from six channels up the fourth (low frequency) is left
 *  out and the surrounds weigh 1.41; mono is one channel, so a mono sine reads 3 LU under the same sine in stereo. */
TOptional<double> Integrated(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate);

/** Loudness range in LU (EBU Tech 3342): the 10th to 95th percentile of the 3 s short-term loudness, every 100 ms, of
 *  the windows above -70 LUFS and above 20 LU under their mean; unset like Integrated, 0 under two such windows. */
TOptional<double> Range(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate);

/** True peak, linear (ITU-R BS.1770-4 Annex 2): the largest magnitude of the signal oversampled 4x (2x from 96 kHz, as
 *  is from 192 kHz) through libebur128's 49-tap interpolator, so a peak between samples counts. 1.0 is 0 dBTP. */
double TruePeak(const TArray<float>& Interleaved, int32 Channels, int32 SampleRate);

/** Runs of at least MinRun consecutive samples of one channel at full scale (|x| >= 0.999): flat tops a clip leaves. */
int32 ClippedRuns(const TArray<float>& Interleaved, int32 Channels, int32 MinRun = 3);
} // namespace McpLoudness
