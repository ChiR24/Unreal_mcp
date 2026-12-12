// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Music/McpBeatTrack.h"

class USoundWave;

// An adaptive score: stems (Sound Waves of one piece, played together), states (a gain per stem) and the quantum on
// which a state change lands (a beat, a bar, or a phrase of bars). The stems' common tempo, beats and first downbeat
// come from their mix by Ellis's beat tracker; each stem then loops a whole number of bars from that downbeat, the
// loop length read to the sample from the stems themselves: a stem that is itself a whole number of bars loops whole
// (the bar is its length over its bars), and otherwise the bar count's length is moved, within the tempo's own
// uncertainty, to where the audio after the loop end best matches the audio at the loop start (normalized cross
// correlation). The clock is set from the reference stem: its quantum is that bar, in whole frames of the engine's own
// arithmetic. Every other stem loops its whole bars at that bar rounded to frames, or its own length when it ends up
// to a frame short of them, so the phase lock holds only as far as those frames agree: the model check's phase-lock
// rule reports the drift that remains, stem by stem.
namespace McpMusicScore
{
struct FStem
{
    FString Path;
    USoundWave* Wave = nullptr;
    int32 Frames = 0;
    int32 Channels = 0;
    double SampleRate = 0.0;
    double PeakLinear = 0.0;   // of the louder channel
    TArray<float> Left, Right; // the imported PCM (a mono stem has Right = Left)
    int32 StartFrame = 0;      // where play starts and the loop starts: the first downbeat
    int32 LoopFrames = 0;
    int32 LoopBars = 0;
    bool bWholeFile = false;   // the loop runs to the stem's end
    double SeamCorrelation = 0.0; // how well the audio after the loop end matches the loop start, -1 to 1
    bool bSeamMeasured = false;   // SeamCorrelation was measured (20 ms or more follow the loop's end)
    bool bAsPlayed = false;       // Left and Right hold the stem as its Wave Player plays it, looped, by output frame
};

struct FState
{
    FString Name;
    TArray<double> Gains; // one per stem, linear
};

struct FScore
{
    TArray<FStem> Stems;
    TArray<FState> States;
    int32 Initial = 0;
    int32 BeatsPerBar = 4;
    int32 QuantumBeats = 4; // the beats a state change waits for at most
    int32 PhraseBars = 4;   // the bars of a phrase (the quantum when it is one)
    double FadeBeats = 1.0;
    double SampleRate = 48000.0;
    double BarFrames = 0.0;  // exact, from the reference stem's loop
    double QuantumFrames() const { return BarFrames * QuantumBeats / FMath::Max(1, BeatsPerBar); }
    double QuantumSeconds() const { return QuantumFrames() / SampleRate; }
    double FadeSeconds() const { return FadeBeats * BarFrames / FMath::Max(1, BeatsPerBar) / SampleRate; }
    double Bpm() const { return BarFrames > 0.0 ? 60.0 * SampleRate * BeatsPerBar / BarFrames : 0.0; }
    McpBeatTrack::FBeats Beats; // of the stems' mix
    int32 Reference = 0;        // the stem the bar was read from
};

/** The stem's imported 16-bit PCM, for the analysis and the audit. */
bool LoadStem(USoundWave* Wave, FStem& Out, FString& OutError);

/** Tempo, downbeat and loops of the loaded stems (all at one sample rate); KnownBpm 0 analyzes the tempo. */
bool Plan(FScore& Score, double KnownBpm, FString& OutError);

/** The stems' mix, mono, from the start: what the beat tracker hears. */
TArray<float> Mix(const FScore& Score);
} // namespace McpMusicScore
