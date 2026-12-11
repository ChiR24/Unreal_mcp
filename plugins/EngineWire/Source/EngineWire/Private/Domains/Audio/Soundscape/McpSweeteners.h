// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicScore.h"

class UMetaSoundSource;
class USoundWave;

// Sweeteners: the one-shots over a soundscape's bed (a bird, a creak, a drip), as a looping stereo MetaSound whose
// events are a Bernoulli process on a clock: a Trigger Repeat ticks every Period seconds from On Play, a Trigger Filter
// lets each tick through with Probability p = rate Period / 60 (so the events come at the rate asked on average,
// and approach a Poisson process of that rate as the tick shrinks, and land on the tick's grid, a beat subdivision when one is asked), and a
// Random Get picks the one-shot by weight, never one of the last few heard (its no-repeat order), into a Wave Player.
// Both random nodes draw from the Int32 graph input Seed, set per emitter, so each emitter plays its own sequence and
// any of them can be replayed exactly: the coin and the pick are the engine's own FRandomStream and FArrayRandomGet.
//
// The proof plays the asset offline at each emitter's seed and checks, event by event, that the one-shot heard at each
// predicted tick is the one predicted (the best least-squares fit of every one-shot to the output there), at the
// predicted frame and at unit gain, that the prediction explains the whole output and nothing plays before the first
// event; then, on an hour of the exact replay, that the events keep the asked rate (the 99% Wilson interval of k of N
// ticks holds p), that the gaps are geometric (chi-square), that the picks follow the weights (chi-square against the
// engine's own picker run on another seed) and keep the no-repeat order, and that the emitters' sequences are
// independent of each other (coincidences against N p^2).
namespace McpSweeteners
{
inline const FName SeedInput(TEXT("Seed"));

struct FSpec
{
    TArray<McpMusicScore::FStem> Sounds; // the one-shots, decoded as played when proving
    TArray<float> Weights;               // empty: equal
    int32 NoRepeats = -1;                // the Random Get's order (-1: half the one-shots)
    double PeriodS = 0.25;
    double RatePerMinute = 6.0;
    double Probability() const { return RatePerMinute * PeriodS / 60.0; }
};

/** What the asset's graph holds, read back node by node. */
struct FWritten
{
    bool bStereo = false, bOneShot = true, bHasSeed = false;
    int32 SeedDefault = -1;
    int32 Clocks = 0;
    bool bClockOnPlay = false;
    double PeriodS = 0.0;
    double Probability = -1.0;
    bool bCoinOnClock = false, bCoinSeeded = false, bPickOnHeads = false, bPickSeeded = false, bShared = true;
    TArray<FString> Waves;
    TArray<float> Weights;
    int32 NoRepeats = 0;
    bool bPlayOnPick = false, bWaveFromPick = false, bLoop = true, bLeft = false, bRight = false;
    TArray<FString> Notes;
};

struct FEvent
{
    int32 Frame = 0;
    int32 Sound = 0;
};

/** The Random Get's no-repeat order as the engine clamps it (none for two one-shots or fewer). */
int32 EffectiveNoRepeats(int32 NoRepeats, int32 Count);

/** The graph read back against the spec: the source, the seed's wiring, the clock, the coin, the picker, the player. */
void CheckGraph(const FWritten& Written, const FSpec& Spec, McpMusicCheck::FChecked& Out);

/** The emitter seeds from a base seed: distinct, non-negative (-1 would ask the engine for a random one). */
TArray<int32> Seeds(int32 Base, int32 Count);

/** The regularized upper incomplete gamma Q(a, x): the chi-square tail for 2a degrees of freedom at 2x. */
double GammaQ(double A, double X);

/** The Wilson score interval of K successes in N at z standard deviations. */
void Wilson(int64 K, int64 N, double Z, double& OutLow, double& OutHigh);

/** What a render at one seed was heard to hold against its replay (Hear): a proof's reply reads it on every engine. */
struct FHeard
{
    McpMusicCheck::FChecked Checked;
    int32 Events = 0, Identified = 0;
    double WorstOffsetFrames = 0.0, WorstGainError = 0.0, ResidualShare = 1.0, PeakDb = -200.0;
};

#if MCP_HAS_GRAPH_IR_METASOUND && __has_include("MetasoundArrayRandomNode.h")
#define MCP_HAS_SWEETENERS 1
/** Tick by tick, the one-shot the graph plays at Seed (INDEX_NONE: the coin fell tails), by the engine's own coin
 * (FRandomStream, one draw a tick) and picker (Metasound::FArrayRandomGet, one draw an event). */
TArray<int32> Draws(const FWritten& Written, int32 Count, int32 Seed, int32 Ticks);

/** The events the graph plays at Seed over Frames, by the engine's own coin and picker on its clock's ticks. */
TArray<FEvent> Replay(const FWritten& Written, int32 Count, int32 Seed, int32 BlockFrames, double SampleRate, int32 Frames);

/** The render at Seed against its replay: identity, timing and gain per event, the residual, the silence before. */
FHeard Hear(const FWritten& Written, const FSpec& Spec, int32 Seed, int32 BlockFrames, const TArray<float>& Left, const TArray<float>& Right);

/** The replays over Hours of ticks, one per seed: rate, gaps, picks, no-repeat order, independence. */
McpMusicCheck::FChecked Statistics(const FWritten& Written, const FSpec& Spec, const TArray<int32>& Seeds, double Hours);

bool Write(UMetaSoundSource& Sound, const FSpec& Spec, int32 Seed, FString& OutError);

bool ReadBack(UMetaSoundSource& Sound, FWritten& Out, FString& OutError);
#else
#define MCP_HAS_SWEETENERS 0
#endif
} // namespace McpSweeteners
