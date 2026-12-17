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
// The proof plays the asset offline at the first four emitters' seeds and checks, event by event, that the one-shot heard
// at each predicted tick is the one predicted (the best least-squares fit of every one-shot to the output there, or tied
// with it), at the predicted frame and at unit gain, that the prediction explains the whole output and nothing plays
// before the first event; then, on the hours of the exact replay at every emitter's seed (the emitters past four are
// replayed, not rendered), that the events keep the asked rate (the 99.9% Wilson interval of k of N ticks holds p),
// that the gaps are geometric (chi-square), that the picks follow the weights (chi-square against the engine's own
// picker run on another seed) and keep the no-repeat order, and that the emitters' sequences are independent of each
// other (each pair's coincidences against the binomial tail of N ticks at p^2).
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

/** The emitter seeds from a base seed: distinct, non-negative (-1 would ask the engine for a random one). */
TArray<int32> Seeds(int32 Base, int32 Count);

/** The regularized upper incomplete gamma Q(a, x): the chi-square tail for 2a degrees of freedom at 2x. */
double GammaQ(double A, double X);

/** The Wilson score interval of K successes in N at z standard deviations. */
void Wilson(int64 K, int64 N, double Z, double& OutLow, double& OutHigh);

/** P(X >= K) and P(X <= K) for X ~ Binomial(N, P). */
double BinomialAtLeast(int64 N, double P, int64 K);
double BinomialAtMost(int64 N, double P, int64 K);

/** The ticks the statistics replay per seed, and the emitters a proof reads: past them a call is refused. */
constexpr int64 MaxStatsTicks = 4000000;
constexpr int32 MaxEmitters = 32;

/** The ticks Hours of PeriodS hold; false with OutError past MaxStatsTicks (or under one tick). */
bool StatsTicks(double Hours, double PeriodS, int32& OutTicks, FString& OutError);

/** Whether the emitters' events, a bit a tick (Fired), coincide as independent ones would (each pair's coincidences
 *  against Binomial(Ticks, P^2), two-sided at 0.001 over every pair); false with bOutRead false, and OutDetail saying
 *  inconclusive, when too few events for dependence to show. */
bool Independent(const TArray<TArray<uint64>>& Fired, int32 Ticks, double P, FString& OutDetail, bool& bOutRead);

/** Rules as a sweetener proof reads them: each passed, missed (counted in Failed), or not measured (nothing in the render
 *  or the replay to read it from): one not measured is listed as not passed and flagged, and not counted as missed. */
struct FRules : McpMusicCheck::FChecked
{
    TArray<int32> Unmeasured; // indices in Rules
    void AddUnmeasured(const TCHAR* Name, const FString& Detail)
    {
        Unmeasured.Add(Rules.Num());
        Rules.Add({Name, false, Detail});
    }
};

/** What a render at one seed was heard to hold against its replay (Hear): a proof's reply reads it on every engine. */
struct FHeard
{
    FRules Checked;
    int32 Events = 0, Identified = 0, Ambiguous = 0; // Ambiguous: identified events another one-shot fits as well
    int32 Untimed = 0;                               // events whose onset was not located (see Hear)
    double WorstOffsetFrames = 0.0, WorstGainError = 0.0, ResidualShare = 1.0, PeakDb = -200.0;
};

#if MCP_HAS_GRAPH_IR_METASOUND && __has_include("MetasoundArrayRandomNode.h")
#define MCP_HAS_SWEETENERS 1
/** The graph read back against the spec: the source, the seed's wiring, the clock, the coin, the picker, the player. */
void CheckGraph(const FWritten& Written, const FSpec& Spec, McpMusicCheck::FChecked& Out);

/** Tick by tick, the one-shot the graph plays at Seed (INDEX_NONE: the coin fell tails), by the engine's own coin
 * (FRandomStream, one draw a tick) and picker (Metasound::FArrayRandomGet, one draw an event). */
TArray<int32> Draws(const FWritten& Written, int32 Count, int32 Seed, int32 Ticks);

/** The events the graph plays at Seed over Frames, by the engine's own coin and picker on its clock's ticks. */
TArray<FEvent> Replay(const FWritten& Written, int32 Count, int32 Seed, int32 BlockFrames, double SampleRate, int32 Frames);

/** The render at Seed against its replay: identity, timing and gain per event, the residual, the silence before. An
 *  event's onset that matches at its tick is there; one that does not is searched for within two blocks while the
 *  render's search budget lasts, and one not located (a silent onset, nothing heard there, or past the budget) leaves
 *  timing unmeasured unless another event is found off its tick. */
FHeard Hear(const FWritten& Written, const FSpec& Spec, int32 Seed, int32 BlockFrames, const TArray<float>& Left, const TArray<float>& Right);

/** The replays over Hours of ticks, one per seed: rate, gaps, picks, no-repeat order, independence (a rule with nothing
 *  in the replays to read it from is not measured). */
FRules Statistics(const FWritten& Written, const FSpec& Spec, const TArray<int32>& Seeds, double Hours);

bool Write(UMetaSoundSource& Sound, const FSpec& Spec, int32 Seed, FString& OutError);

/** Whether Write can rewrite Sound whole: false with OutError when it holds an input named Seed of another type (Write
 *  would remove its nodes, then fail to wire the seed). Asked before anything is written. */
bool CanWrite(UMetaSoundSource& Sound, FString& OutError);

bool ReadBack(UMetaSoundSource& Sound, FWritten& Out, FString& OutError);
#else
#define MCP_HAS_SWEETENERS 0
#endif
} // namespace McpSweeteners
