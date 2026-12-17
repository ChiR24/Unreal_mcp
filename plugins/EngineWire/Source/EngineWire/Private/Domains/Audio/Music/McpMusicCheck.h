// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Music/McpMusicScore.h"

// What an adaptive-music MetaSound does, checked against the score it should play, two ways.
//
// The model check reads the graph back from the asset (McpMusicGraph::ReadBack) and explores it as a finite transition
// system: a configuration is the gain each stem has latched (the state row its Array Get last read, or the row its
// index pin is fixed to) and the state requested; the events are a request of any state and a clock tick, with the
// semantics of the engine's nodes (an Array Get latches on its trigger only, and keeps its value for an index outside
// its array; a stem whose latch is not on the clock never changes). Breadth-first search over every reachable
// configuration proves or refutes, with the shortest event trace as the counterexample:
//  - reach: every state's mix is reachable from the initial one;
//  - response: from every reachable configuration, a request is the whole mix after the next tick (bounded response,
//    one quantum), and no reachable configuration mixes rows of different states.
// The timing is checked in the engine's own arithmetic: the clock's period in frames as the Trigger Repeat counts it
// (from the float literal), every stem's loop start, end and length in frames as the wave reader truncates them, the
// drift between the clock and each loop over an hour, the crossfade against the quantum, the start of every stem on
// the same frame, and the loudest state's worst-case peak (gains are linear, so a crossfade never exceeds its ends).
//
// The audit plays the asset offline with state requests at scripted times (off the quantum) and reads, window by
// window, every stem's gain from the output by least squares on the stems' own samples at their loop positions; it
// checks that each change lands on the tick the model predicts (the engine's block-rate latch and fade, ramped across
// each block by Multiply), that the gains follow the model, that the stems explain the output (residual), that the
// played music keeps the clock's tempo and phase (Ellis's tracker on the render), and the peak.
namespace McpMusicCheck
{
struct FWrittenStem
{
    FString WavePath;
    bool bPlayOnPlay = false, bLoop = false, bMaintainSync = false;
    double StartTimeS = -1.0, LoopStartS = -1.0, LoopDurationS = -1.0, PitchShift = 0.0;
    TArray<double> Gains;     // the Array Get's literal
    bool bIndexFromState = false;
    int32 IndexDefault = 0;
    bool bLatchOnClock = false;
    double FadeS = -1.0;      // the InterpTo's time
    bool bLeft = false, bRight = false; // the gained wave reaches each output
};

struct FWritten
{
    bool bStereo = false, bOneShot = true;
    bool bHasState = false;
    int32 StateDefault = 0;
    bool bClockOnPlay = false;
    int32 Clocks = 0;
    double PeriodS = 0.0;     // 0 when another node feeds the clock's Period (noted)
    TArray<FWrittenStem> Stems;
    TArray<FString> Notes;    // what the reading could not place
};

/** A rule and what it found. Most rules prove the score and a miss fails the verdict; an advisory rule reads a property
 *  of the stems' own audio (their levels, their beat), which the graph cannot change: a miss is reported and fails no
 *  verdict (nor refuses a compile); an inconclusive one had nothing to measure: it never passes, and a verdict with one
 *  and no miss is inconclusive, not pass. */
struct FRule
{
    FString Name;
    bool bPass = false;
    FString Detail;
    bool bAdvisory = false;
    bool bInconclusive = false; // never passed
};

struct FChecked
{
    TArray<FRule> Rules;
    int32 Failed = 0;       // rules that prove the score, missed
    int32 Advised = 0;      // advisory rules missed
    int32 Inconclusive = 0; // rules with nothing to measure
    int32 Configurations = 0;
    double ClockDriftMsPerHour = 0.0;
    void Add(const TCHAR* Name, bool bPass, const FString& Detail)
    {
        Rules.Add({Name, bPass, Detail});
        Failed += bPass ? 0 : 1;
    }
    void Advise(const TCHAR* Name, bool bPass, const FString& Detail)
    {
        Rules.Add({Name, bPass, Detail, true, false});
        Advised += bPass ? 0 : 1;
    }
    void AddInconclusive(const TCHAR* Name, const FString& Detail)
    {
        Rules.Add({Name, false, Detail, false, true});
        ++Inconclusive;
    }
};

/** The verdict of rules Failed missed and Inconclusive could not measure: fail, else inconclusive, else pass. */
inline const TCHAR* Verdict(int32 Failed, int32 Inconclusive)
{
    return Failed > 0 ? TEXT("fail") : Inconclusive > 0 ? TEXT("inconclusive") : TEXT("pass");
}

/** Engine frames of a stem's loop, as FSoundWaveProxyReader computes them from the float times. */
struct FLoopFrames
{
    int32 Start = 0, LoopStart = 0, LoopEnd = 0;
};
FLoopFrames EngineLoop(const FWrittenStem& Stem, int32 WaveFrames, double SampleRate);

/** The clock's period in frames as the Trigger Repeat node counts it. */
double EnginePeriodFrames(double PeriodS, double SampleRate);

/** The states a read-back graph holds: the rows every gain table that State indexes has. A State past them changes no
 *  mix (that Array Get keeps its last value); 0 when no gain table reads State. */
int32 StateCount(const FWritten& Written);

/** Whether a read-back graph keeps time as a score does: one clock, started by On Play, ticking a finite, positive
 *  period set on it (a Period another node feeds reads back as none: its value is not in the graph), and every gain
 *  table State indexes latched on it, so a state set on the playing sound lands on the next tick and the clock's period
 *  is the quantum to play on; false with OutError saying what is missing. */
bool ClockDrives(const FWritten& Written, FString& OutError);

/** The model check of a read-back graph against the score (Score's stems in the graph's order). */
FChecked ModelCheck(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames);

/** Whether two graphs read back alike in everything the model check and the audit read (the proof of one is the proof
 *  of the other). */
bool SameGraph(const FWritten& A, const FWritten& B);

struct FRequest
{
    int32 Frame = 0; // block aligned
    int32 State = 0;
};

/** The longest render a proof plays, s: two and a half minutes of stereo output. */
constexpr double MaxProofSeconds = 150.0;

/** The samples a proof's renders hold at once (the score's and each stem's, stereo floats), at most: the shared render's
 *  budget (McpMetaSoundRender::HeldBudget), so a proof never runs past it alone. */
constexpr int64 MaxProofBytes = int64(1) << 30;

/** The longest render, in whole blocks, a proof of Score may play: MaxProofSeconds, or less when the score's render and
 *  one per stem would hold more than MaxProofBytes at Score's rate (many stems at a high rate). */
int32 MaxProofFrames(const McpMusicScore::FScore& Score, int32 BlockFrames);

/** State requests off the quantum: every state once, then back to the first, two quanta apart; OutFrames the render
 *  that hears the last change and its fade and crosses every loop's seam once, at most MaxProofFrames. */
TArray<FRequest> Schedule(const McpMusicScore::FScore& Score, int32 BlockFrames, int32& OutFrames);

/** Whether Score can be proved at BlockFrames: its last scheduled change and its fade end within MaxProofFrames (worked
 *  out in double, before any frame becomes an int32), and (bFade, a compile) its crossfade ends a block before the next
 *  change can land; false with OutError before anything plays. */
bool Provable(const McpMusicScore::FScore& Score, int32 BlockFrames, bool bFade, FString& OutError);

struct FAudit
{
    FChecked Checked;
    double LatencyFrames = 0.0;
    double WorstGainError = 0.0;
    double WorstLandingMs = 0.0;
    double ResidualShare = 1.0;
    double PlayedBpm = 0.0;
    double PeakDb = 0.0;
    int32 SeamsCrossed = 0;
};

/** The played render (stereo) against the model's prediction for the schedule. */
FAudit Audit(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames, const TArray<FRequest>& Requests, const TArray<float>& Left,
             const TArray<float>& Right);
} // namespace McpMusicCheck
