// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Misc/Paths.h"

// What the model check and the render audit share: names for their details, the clock's ticks, the gains the engine's
// nodes hold block by block, a small dense solve, and the render read against the stems.
namespace McpMusicCheck
{
constexpr double GainTolerance = 1e-5; // float literals

inline FString StateName(const McpMusicScore::FScore& Score, int32 S)
{
    return Score.States.IsValidIndex(S) ? Score.States[S].Name : FString::Printf(TEXT("#%d"), S);
}

inline FString StemName(const McpMusicScore::FScore& Score, int32 I)
{
    return Score.Stems.IsValidIndex(I) ? FPaths::GetBaseFilename(Score.Stems[I].Path) : FString::Printf(TEXT("stem %d"), I);
}

/** The clock's ticks, in frames, as the Trigger Repeat node places them: a double counter advanced by the period,
 *  each tick at the counter rounded, the counter moved back a block after each block. */
TArray<int32> Ticks(double PeriodFrames, int32 BlockFrames, int32 Frames);

/** The gain each stem's Multiply holds at the end of every block, by the engine's nodes: the Array Get latches on a
 *  tick in its block, the InterpTo starts a linear fade on a changed target and steps it a block's time per block
 *  (Audio::FVolumeFader), and Multiply ramps from the last block's value to this one's across the block. */
TArray<TArray<double>> PredictBlocks(const FWritten& Written, int32 BlockFrames, double SampleRate, const TArray<FRequest>& Requests, int32 Frames);

/** A small dense solve (Gaussian elimination, partial pivoting); false when singular. */
bool Solve(TArray<double> A, TArray<double> B, int32 N, TArray<double>& X);

/** The model check's rules on the graph read back, apart from its transition system: wiring, clock, phase lock, fade
 *  and headroom (advisory). */
void CheckWiring(const FWritten& Written, const McpMusicScore::FScore& Score, FChecked& Out);
void CheckTiming(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames, FChecked& Out);

/** A render read against the stems: where each stem is at an output frame, and the model's gain there. */
struct FPlayback
{
    const FWritten& Written;
    const McpMusicScore::FScore& Score;
    const TArray<float>& Left;
    const TArray<float>& Right;
    int32 BlockFrames = 0, K = 0, Frames = 0, Blocks = 0, Lag = 0;
    double SR = 48000.0;
    TArray<FLoopFrames> Loops;
    TArray<TArray<double>> Predicted;

    FPlayback(const FWritten& InWritten, const McpMusicScore::FScore& InScore, int32 InBlockFrames, const TArray<FRequest>& Requests, const TArray<float>& InLeft,
              const TArray<float>& InRight);
    /** Stem I's frame at output frame N (wave players start on the first block): a stem already as played is read by
     *  output frame, imported PCM through the written loop; INDEX_NONE before it starts or past its end. */
    int32 Position(int32 I, int32 N) const;
    /** The model's gain of stem I at output frame N, ramped across its block as Multiply ramps it. */
    double GainAt(int32 I, int32 N) const;
};

/** The gains read window by window against the model's own mix, and what the fitted stems leave unexplained. */
struct FGainRead
{
    int32 PerWindow = 4;
    double Rms = 1.0, Worst = 0.0, WorstAtS = 0.0, ResidualShare = 1.0;
    int32 WorstStem = 0;
    int32 Windows = 0, Aliased = 0; // the windows read, and those where stems play one signal (no gain read there)
    bool bMeasured = false;         // some window read a gain: with none, Rms and Worst measure nothing
};
FGainRead ReadGains(const FPlayback& Play);

/** Where the scheduled changes landed against the ticks the model predicts (McpMusicLand.cpp). */
struct FLandings
{
    TArray<FString> Details;
    double WorstMs = 0.0;
    bool bAll = false; // no change landed off its tick, or after the render
    int32 Unread = 0;  // changes whose landing the output does not tell apart (inconclusive)
};
FLandings Land(const FPlayback& Play, const TArray<FRequest>& Requests, int32 PerWindow);
} // namespace McpMusicCheck
