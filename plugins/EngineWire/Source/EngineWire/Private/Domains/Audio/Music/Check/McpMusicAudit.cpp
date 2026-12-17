// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"
#include "Domains/Audio/Music/McpBeatTrack.h"

namespace McpMusicCheck
{
namespace
{
// The latency: the lag (within a few blocks) at which the predicted mix best matches a quarter second of the output
// from the eighth block; bOutMeasured false when the predicted mix is silent there at every lag (nothing to match).
int32 FindLag(const FPlayback& Play, bool& bOutMeasured)
{
    bOutMeasured = false;
    const int32 BlockFrames = Play.BlockFrames, Frames = Play.Frames;
    const int32 Span = FMath::Min(Frames / 4, FMath::RoundToInt(0.25 * Play.SR));
    const int32 From = FMath::Min(Frames - Span - 1, 8 * BlockFrames);
    double Best = -1e300;
    int32 Lag = 0;
    for (int32 Try = -2 * BlockFrames; Try <= 4 * BlockFrames; ++Try)
    {
        double Dot = 0.0, Energy = 0.0;
        for (int32 N = From; N < From + Span; N += 2)
        {
            double Mix = 0.0;
            for (int32 I = 0; I < Play.K; ++I)
            {
                const int32 P = Play.Position(I, N - Try);
                if (P != INDEX_NONE)
                {
                    Mix += Play.GainAt(I, N) * (Play.Score.Stems[I].Left[P] + Play.Score.Stems[I].Right[P]);
                }
            }
            Dot += Mix * (Play.Left[N] + Play.Right[N]);
            Energy += Mix * Mix;
        }
        const double Match = Energy > 0.0 ? Dot / FMath::Sqrt(Energy) : -1e300;
        bOutMeasured = bOutMeasured || Energy > 0.0;
        if (Match > Best)
        {
            Best = Match;
            Lag = Try;
        }
    }
    return Lag;
}

struct FTempo
{
    double Bpm = 0.0, Wanted = 0.0, Level = 1.0, Error = 1.0, PhaseMs = 1e9;
    bool bHeard = false; // the tracker found a beat
};

// The played tempo and phase, by the beat tracker on the render; the beats against the clock's grid in output time
// (the music's downbeat is at the first frame, plus the latency).
FTempo PlayedTempo(const FPlayback& Play, double& OutPeakDb)
{
    const McpMusicScore::FScore& Score = Play.Score;
    TArray<float> Mono;
    Mono.SetNumUninitialized(Play.Frames);
    float Peak = 0.f;
    for (int32 N = 0; N < Play.Frames; ++N)
    {
        Mono[N] = 0.5f * (Play.Left[N] + Play.Right[N]);
        Peak = FMath::Max(Peak, FMath::Max(FMath::Abs(Play.Left[N]), FMath::Abs(Play.Right[N])));
    }
    OutPeakDb = 20.0 * FMath::LogX(10.0, FMath::Max(double(Peak), 1e-12));
    McpBeatTrack::FOptions Options;
    Options.BeatsPerBar = Score.BeatsPerBar;
    const McpBeatTrack::FBeats Played = McpBeatTrack::Track(Mono, Play.SR, Options);
    FTempo Out;
    Out.bHeard = Played.bValid;
    Out.Bpm = Played.Bpm;
    Out.Wanted = Score.Bpm();
    for (const double Each : {1.0, 2.0, 0.5, 1.5, 2.0 / 3.0})
    {
        if (Played.bValid && FMath::Abs(Played.Bpm / (Out.Wanted * Each) - 1.0) < FMath::Abs(Played.Bpm / (Out.Wanted * Out.Level) - 1.0))
        {
            Out.Level = Each;
        }
    }
    Out.Error = Played.bValid ? FMath::Abs(Played.Bpm / (Out.Wanted * Out.Level) - 1.0) : 1.0;
    TArray<double> Offsets;
    const double BeatFrames = Score.BarFrames / FMath::Max(1, Score.BeatsPerBar) / Out.Level;
    for (const double Beat : Played.Beats)
    {
        const double At = Beat * Play.SR - Play.Lag;
        Offsets.Add(FMath::Abs(At - FMath::RoundToDouble(At / BeatFrames) * BeatFrames) / Play.SR * 1000.0);
    }
    Offsets.Sort();
    Out.PhaseMs = Offsets.Num() ? Offsets[Offsets.Num() / 2] : 1e9;
    return Out;
}
} // namespace

FAudit Audit(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames, const TArray<FRequest>& Requests, const TArray<float>& Left,
             const TArray<float>& Right)
{
    FAudit Out;
    FPlayback Play(Written, Score, BlockFrames, Requests, Left, Right);
    const int32 K = Play.K, Frames = Play.Frames;
    const double SR = Play.SR;
    if (K == 0 || Frames < 4 * BlockFrames)
    {
        Out.Checked.Add(TEXT("played"), false, TEXT("the render is empty"));
        return Out;
    }
    // Silence measures nothing: no rule is read from it (its peak would pass headroom).
    if (!Left.ContainsByPredicate([](float X) { return X != 0.f; }) && !Right.ContainsByPredicate([](float X) { return X != 0.f; }))
    {
        Out.Checked.Add(TEXT("played"), false, FString::Printf(TEXT("the %.1f s render is silent: nothing was measured"), Frames / SR));
        return Out;
    }
    bool bLagRead = false;
    Play.Lag = FindLag(Play, bLagRead);
    const int32 Lag = Play.Lag;
    Out.LatencyFrames = Lag;
    const FGainRead Gains = ReadGains(Play);
    Out.ResidualShare = Gains.ResidualShare;
    Out.WorstGainError = Gains.Worst;
    const FLandings Landings = Land(Play, Requests, Gains.PerWindow);
    Out.WorstLandingMs = Landings.WorstMs;
    const FTempo Tempo = PlayedTempo(Play, Out.PeakDb);
    Out.PlayedBpm = Tempo.Bpm;

    int32 Seams = 0;
    for (int32 I = 0; I < K; ++I)
    {
        const int64 Length = FMath::Max(1, Play.Loops[I].LoopEnd - Play.Loops[I].LoopStart);
        Seams = FMath::Max(Seams, int32((int64(Play.Loops[I].Start) + Frames - Lag - Play.Loops[I].LoopStart) / Length));
    }
    Out.SeamsCrossed = Seams;

    FChecked& C = Out.Checked;
    if (!bLagRead)
    {
        // The stems as mixed are silent where the lag is read: a lag of 0 is assumed, not measured.
        C.AddInconclusive(TEXT("latency"), TEXT("inconclusive: the model's mix is silent where the lag is read (a quarter second from the eighth block), so the stems are read with none"));
    }
    else
    {
        C.Add(TEXT("latency"), FMath::Abs(Lag) <= BlockFrames, FMath::Abs(Lag) <= BlockFrames ? FString::Printf(TEXT("the stems play from the first block (lag %d frames)"), Lag)
                                                                                           : FString::Printf(TEXT("the stems lag the graph by %d frames (%.1f ms)"), Lag, 1000.0 * Lag / SR));
    }
    // A change off its tick (or after the render) fails; one whose landing the output cannot tell apart is not read, and
    // with none off its tick the rule is then inconclusive, not passed.
    const FString Changes = Landings.Details.Num() ? FString::Join(Landings.Details, TEXT("; ")) : FString(TEXT("no state change in the score to play"));
    if (Landings.bAll && Landings.Unread > 0)
    {
        C.AddInconclusive(TEXT("transitions"), FString::Printf(TEXT("inconclusive: %d change%s not read (%s)"), Landings.Unread, Landings.Unread == 1 ? TEXT("'s landing is") : TEXT("s' landings are"), *Changes));
    }
    else
    {
        C.Add(TEXT("transitions"), Landings.bAll, Changes);
    }
    const FString Aliased = Gains.Aliased ? FString::Printf(TEXT("; in %d of %d windows stems play one signal, so their gains there are not read"), Gains.Aliased, Gains.Windows)
                                          : FString();
    if (!Gains.bMeasured)
    {
        // No window read a gain: an RMS of nothing is no measurement.
        C.AddInconclusive(TEXT("gains"), FString::Printf(TEXT("inconclusive: no window reads a stem's gain%s"), *Aliased));
    }
    else
    {
        C.Add(TEXT("gains"), Gains.Rms <= 0.02, FString::Printf(TEXT("the stems' gains, window by window (%d blocks), %.4f RMS from the model (precision weighted); worst read to 0.01: %.3f, %s at %.2f s%s"),
                                                             Gains.PerWindow, Gains.Rms, Gains.Worst, *StemName(Score, Gains.WorstStem), Gains.WorstAtS, *Aliased));
    }
    C.Add(TEXT("residual"), Out.ResidualShare <= 0.01, FString::Printf(TEXT("the stems at their loop positions explain all but %.4f%% of the output's energy over %.1f s, across %d loop seams"),
                                                                       100.0 * Out.ResidualShare, Frames / SR, Seams));
    // Advisory: what the beat tracker hears in the stems as mixed and how loud they play are the stems' own (a beatless
    // pad, stems mastered near full scale); the clock, the loops and every landing are proven above.
    C.Advise(TEXT("tempo"), Tempo.Error <= 0.001 && Tempo.PhaseMs <= 5.0,
             !Tempo.bHeard ? FString::Printf(TEXT("the beat tracker hears no beat in the render (the score's %.3f BPM)"), Tempo.Wanted)
                           : FString::Printf(TEXT("played at %.3f BPM by the beat tracker (the score's %.3f%s), beats a median %.2f ms off the clock's grid"), Tempo.Bpm, Tempo.Wanted,
                                             Tempo.Level == 1.0 ? TEXT("") : *FString::Printf(TEXT(" at %.2f times its metrical level"), Tempo.Level), Tempo.PhaseMs));
    C.Advise(TEXT("headroom"), Out.PeakDb <= -1.0, FString::Printf(TEXT("peak %.1f dBFS"), Out.PeakDb));
    return Out;
}
} // namespace McpMusicCheck
