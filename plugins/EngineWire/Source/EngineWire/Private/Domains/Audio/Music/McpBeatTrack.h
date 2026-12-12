// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The beats of a piece of music, by Ellis's dynamic-programming beat tracker (D. P. W. Ellis, "Beat Tracking by
// Dynamic Programming", J. New Music Research 36(1), 2007), as the paper builds it:
//  - onset strength: a 32 ms Hann STFT every 4 ms, mapped to 40 Mel bands up to 4 kHz, in dB (80 dB range), its
//    first difference in time half-wave rectified and summed over the bands, high-passed at about 0.4 Hz (the
//    paper's [1 -1] / [1 -0.99] at its 250 Hz frame rate) and smoothed by a 20 ms Gaussian, then scaled to unit
//    standard deviation;
//  - global tempo: the envelope's autocorrelation weighted by a Gaussian on log lag around a 0.5 s beat (1.4 octaves
//    wide), and of TPS2 (duple) and TPS3 (triple) the one with the larger peak names the period;
//  - beats: C*(t) = O(t) + max over the previous beat t - tau in [t - 2p, t - p/2] of C*(t - tau) - alpha log(tau/p)^2
//    with the paper's alpha = 680, the best final beat taken within the last period and traced back.
// The tempo is then read to a fraction of a sample from the beats themselves, by least squares on beat index (the
// beats sit on 4 ms frames; the line through them does not; each beat index is one detection), and the bar's first beat
// is the beat phase that scores highest on two cues, each taken relative to its mean over the phases and summed: the
// beat-synchronous spectral difference (Davies and Plumbley: chords and bass change at the bar line) and the
// low-frequency onset (the bass and kick accent); a named simplification of downbeat tracking, which learned trackers
// such as Boeck, Krebs and Widmer 2016 do from more cues. Music with no onset at all (silence) has no beats.
namespace McpBeatTrack
{
struct FOptions
{
    int32 BeatsPerBar = 4;
    double PriorBeatS = 0.5;   // the tempo prior's centre (120 BPM)
    double PriorOctaves = 1.4; // and its width
    double Tightness = 680.0;  // alpha
    double KnownBpm = 0.0;     // when the tempo is given, the tracker only places the beats
};

struct FBeats
{
    bool bValid = false;
    double Bpm = 0.0;
    double PeriodS = 0.0;      // from the beats, by least squares
    double FirstBeatS = 0.0;   // the fitted line at beat 0
    double FirstDownbeatS = 0.0;
    int32 DownbeatPhase = 0;   // of the beat index
    double TempoBpm = 0.0;     // the autocorrelation's period, before the beats refine it; the caller's KnownBpm when given
    bool bTriple = false;      // TPS3 won over TPS2
    double JitterS = 0.0;      // RMS of the beats about the fitted line
    double DownbeatContrast = 0.0; // how far the best phase's two cues stand above the next best's, 0..1 (0 with no
                                   // evidence on any phase, 1 with one beat a bar)
    TArray<double> Beats;      // seconds
    TArray<double> Downbeats;  // seconds
    double FrameRate = 250.0;
};

FBeats Track(const TArray<float>& Mono, double SampleRate, const FOptions& Options = FOptions());

/** The onset strength envelope alone (unit standard deviation), one value per 4 ms frame; for the tests. */
TArray<double> OnsetStrength(const TArray<float>& Mono, double SampleRate, double& OutFrameRate, TArray<double>* OutLowBand = nullptr, TArray<double>* OutMel = nullptr);

constexpr int32 MelBands = 40;
} // namespace McpBeatTrack
