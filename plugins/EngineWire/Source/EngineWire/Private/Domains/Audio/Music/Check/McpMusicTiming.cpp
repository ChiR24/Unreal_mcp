// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"

namespace McpMusicCheck
{
// Wiring: what the reading found, stem by stem.
void CheckWiring(const FWritten& Written, const McpMusicScore::FScore& Score, FChecked& Out)
{
    const int32 K = Written.Stems.Num();
    TArray<FString> Problems;
    if (!Written.bStereo)
    {
        Problems.Add(TEXT("the output is not stereo"));
    }
    if (Written.bOneShot)
    {
        Problems.Add(TEXT("it is a one-shot source (music loops until stopped)"));
    }
    if (!Written.bHasState)
    {
        Problems.Add(TEXT("no Int32 graph input State"));
    }
    if (K != Score.Stems.Num())
    {
        Problems.Add(FString::Printf(TEXT("%d stems played, the score has %d"), K, Score.Stems.Num()));
    }
    for (int32 I = 0; I < FMath::Min(K, Score.Stems.Num()); ++I)
    {
        const FWrittenStem& Stem = Written.Stems[I];
        if (Stem.WavePath != Score.Stems[I].Path)
        {
            Problems.Add(FString::Printf(TEXT("stem %d plays %s, the score's is %s"), I, *Stem.WavePath, *Score.Stems[I].Path));
        }
        if (!Stem.bPlayOnPlay)
        {
            Problems.Add(FString::Printf(TEXT("%s does not start on On Play"), *StemName(Score, I)));
        }
        if (!Stem.bLeft || !Stem.bRight)
        {
            Problems.Add(FString::Printf(TEXT("%s does not reach the %s output through its gain"), *StemName(Score, I), !Stem.bLeft ? TEXT("left") : TEXT("right")));
        }
    }
    Problems.Append(Written.Notes);
    Out.Add(TEXT("wiring"), Problems.Num() == 0, Problems.Num() == 0 ? FString::Printf(TEXT("%d stems, each from On Play through its latched gain to both outputs; State input; one clock"), K)
                                                                      : FString::Join(Problems, TEXT("; ")));
}

// Timing, in the engine's arithmetic.
void CheckTiming(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames, FChecked& Out)
{
    const int32 S = Score.States.Num(), K = Written.Stems.Num();
    const double SR = Score.SampleRate;
    const double Period = EnginePeriodFrames(Written.PeriodS, SR), Quantum = Score.QuantumFrames();
    {
        bool bAll = Written.bClockOnPlay && Written.Clocks == 1;
        for (const FWrittenStem& Stem : Written.Stems)
        {
            bAll = bAll && Stem.bLatchOnClock;
        }
        Out.Add(TEXT("clock"), bAll && FMath::Abs(Period - Quantum) <= 0.01,
                FString::Printf(TEXT("%s; period %.4f frames (%.6f s), the quantum %.4f frames (%d beats at %.3f BPM)"),
                                bAll ? TEXT("one clock, started on On Play, latches every stem") : TEXT("not every stem latches on one clock started on On Play"), Period, Period / SR, Quantum,
                                Score.QuantumBeats, Score.Bpm()));
    }
    {
        TArray<FString> Off;
        double WorstMsPerHour = 0.0;
        int32 CommonStart = INDEX_NONE;
        bool bAligned = true;
        for (int32 I = 0; I < FMath::Min(K, Score.Stems.Num()); ++I)
        {
            const FWrittenStem& Stem = Written.Stems[I];
            const FLoopFrames Loop = EngineLoop(Stem, Score.Stems[I].Frames, SR);
            const int32 Length = Loop.LoopEnd - Loop.LoopStart;
            if (!Stem.bLoop)
            {
                Off.Add(FString::Printf(TEXT("%s does not loop"), *StemName(Score, I)));
                continue;
            }
            if (Loop.Start != Loop.LoopStart || Loop.Start != Score.Stems[I].StartFrame)
            {
                bAligned = false;
                Off.Add(FString::Printf(TEXT("%s starts at frame %d and loops from %d; the downbeat is %d"), *StemName(Score, I), Loop.Start, Loop.LoopStart, Score.Stems[I].StartFrame));
            }
            if (CommonStart == INDEX_NONE)
            {
                CommonStart = Loop.Start;
            }
            else if (Loop.Start != CommonStart)
            {
                bAligned = false;
            }
            if (Length != Score.Stems[I].LoopFrames)
            {
                Off.Add(FString::Printf(TEXT("%s loops %d frames, the score's %d bars are %d"), *StemName(Score, I), Length, Score.Stems[I].LoopBars, Score.Stems[I].LoopFrames));
            }
            const double Quanta = Length / FMath::Max(Period, 1.0);
            const int32 Whole = FMath::Max(1, FMath::RoundToInt(Quanta));
            const double DriftPerLoop = Length - Whole * Period; // frames the music moves against the clock per loop
            const double MsPerHour = FMath::Abs(DriftPerLoop) * (3600.0 * SR / FMath::Max(Length, 1)) / SR * 1000.0;
            WorstMsPerHour = FMath::Max(WorstMsPerHour, MsPerHour);
            if (MsPerHour > 1.0)
            {
                Off.Add(FString::Printf(TEXT("%s's loop is %.4f quanta: it drifts %.2f ms an hour against the clock"), *StemName(Score, I), Quanta, MsPerHour));
            }
            if (Stem.PitchShift != 0.0 || !Stem.bMaintainSync)
            {
                Off.Add(FString::Printf(TEXT("%s is pitch shifted or not held in sync"), *StemName(Score, I)));
            }
        }
        Out.ClockDriftMsPerHour = WorstMsPerHour;
        Out.Add(TEXT("phase-lock"), Off.Num() == 0 && bAligned,
                Off.Num() == 0 ? FString::Printf(TEXT("every stem starts on the downbeat (frame %d) and loops a whole number of quanta; worst drift against the clock %.3f ms an hour"),
                                                 CommonStart, WorstMsPerHour)
                               : FString::Join(Off, TEXT("; ")));
    }
    {
        // Every stem's own fade: one stem cut short or drawn out against the score is a wrong crossfade even when another
        // stem fades as written.
        const double Room = (Quantum - BlockFrames) / SR;
        TArray<FString> Off;
        for (int32 I = 0; I < K; ++I)
        {
            const double Fade = Written.Stems[I].FadeS;
            if (!(Fade >= 0.0 && Fade <= Room + 1e-6 && FMath::Abs(Fade - Score.FadeSeconds()) <= 1e-4))
            {
                Off.Add(FString::Printf(TEXT("%s fades over %.3f s"), *StemName(Score, I), Fade));
            }
        }
        const FString Each = Off.Num() ? FString::Join(Off, TEXT(", ")) : TEXT("every stem crossfades over it");
        Out.Add(TEXT("fade"), Off.Num() == 0 && Score.FadeSeconds() <= Room + 1e-6,
                FString::Printf(TEXT("the score's crossfade %.3f s, to end before the next possible change %.3f s later: %s"), Score.FadeSeconds(), Room, *Each));
    }
    {
        // Advisory: the stems' own peaks summed, a bound no mix need reach (and the stems' levels are theirs, not the
        // graph's): reported, never failing the verdict; the render's peak is read as it plays.
        double Worst = 0.0;
        int32 WorstState = 0;
        for (int32 State = 0; State < S; ++State)
        {
            double Sum = 0.0;
            for (int32 I = 0; I < FMath::Min(K, Score.Stems.Num()); ++I)
            {
                const double G = Written.Stems[I].Gains.IsValidIndex(State) ? Written.Stems[I].Gains[State] : 0.0;
                Sum += FMath::Abs(G) * Score.Stems[I].PeakLinear;
            }
            if (Sum > Worst)
            {
                Worst = Sum;
                WorstState = State;
            }
        }
        const double Db = 20.0 * FMath::LogX(10.0, FMath::Max(Worst, 1e-12));
        Out.Advise(TEXT("headroom"), Db <= -1.0, FString::Printf(TEXT("worst case (every stem's peak at once) %.1f dBFS in %s; a crossfade is a convex mix of its ends"), Db, *StateName(Score, WorstState)));
    }
}
} // namespace McpMusicCheck
