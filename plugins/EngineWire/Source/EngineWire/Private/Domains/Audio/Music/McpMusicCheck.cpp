// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpBeatTrack.h"

namespace McpMusicCheck
{
namespace
{
constexpr double GainTolerance = 1e-5; // float literals

FString StateName(const McpMusicScore::FScore& Score, int32 S)
{
    return Score.States.IsValidIndex(S) ? Score.States[S].Name : FString::Printf(TEXT("#%d"), S);
}

FString StemName(const McpMusicScore::FScore& Score, int32 I)
{
    return Score.Stems.IsValidIndex(I) ? FPaths::GetBaseFilename(Score.Stems[I].Path) : FString::Printf(TEXT("stem %d"), I);
}

// The clock's ticks, in frames, as the Trigger Repeat node places them: a double counter advanced by the period,
// each tick at the counter rounded, the counter moved back a block after each block.
TArray<int32> Ticks(double PeriodFrames, int32 BlockFrames, int32 Frames)
{
    TArray<int32> Out;
    double Counter = 0.0;
    PeriodFrames = FMath::Max(1.0, PeriodFrames);
    for (int32 Block = 0; Block * BlockFrames < Frames; ++Block)
    {
        while (Counter <= double(BlockFrames))
        {
            Out.Add(Block * BlockFrames + FMath::RoundToInt(Counter));
            Counter += PeriodFrames;
        }
        Counter -= double(BlockFrames);
    }
    return Out;
}

// The gain each stem's Multiply holds at the end of every block, by the engine's nodes: the Array Get latches on a
// tick in its block, the InterpTo starts a linear fade on a changed target and steps it a block's time per block
// (Audio::FVolumeFader), and Multiply ramps from the last block's value to this one's across the block.
TArray<TArray<double>> PredictBlocks(const FWritten& Written, int32 BlockFrames, double SampleRate, const TArray<FRequest>& Requests, int32 Frames)
{
    const int32 Blocks = (Frames + BlockFrames - 1) / BlockFrames;
    const TArray<int32> TickFrames = Ticks(EnginePeriodFrames(Written.PeriodS, SampleRate), BlockFrames, Frames);
    TArray<bool> TickIn;
    TickIn.Init(false, Blocks + 1);
    for (const int32 T : TickFrames)
    {
        // A tick at the very end of a block (the counter equal to the block size) is read by the next block's nodes.
        TickIn[FMath::Min(T / BlockFrames, Blocks)] = true;
    }
    const double Dt = BlockFrames / SampleRate;
    TArray<TArray<double>> Out;
    Out.SetNum(Written.Stems.Num());
    for (int32 I = 0; I < Written.Stems.Num(); ++I)
    {
        const FWrittenStem& Stem = Written.Stems[I];
        auto Row = [&](int32 Index, double Fallback) { return Stem.Gains.IsValidIndex(Index) ? Stem.Gains[Index] : Fallback; };
        int32 Request = Written.StateDefault;
        double Latched = Row(Stem.bIndexFromState ? Written.StateDefault : Stem.IndexDefault, 0.0);
        double Value = Latched, From = Latched, Elapsed = 0.0;
        bool bFading = false;
        int32 Next = 0;
        Out[I].SetNumUninitialized(Blocks);
        for (int32 B = 0; B < Blocks; ++B)
        {
            while (Next < Requests.Num() && Requests[Next].Frame <= B * BlockFrames)
            {
                Request = Requests[Next++].State;
            }
            if (TickIn[B] && Stem.bLatchOnClock)
            {
                const int32 Index = Stem.bIndexFromState ? Request : Stem.IndexDefault;
                if (Stem.Gains.IsValidIndex(Index) && !FMath::IsNearlyEqual(Stem.Gains[Index], Latched))
                {
                    Latched = Stem.Gains[Index];
                    From = Value;
                    Elapsed = 0.0;
                    bFading = true;
                }
            }
            if (bFading)
            {
                Elapsed += Dt;
                const double Alpha = Stem.FadeS > 0.0 ? FMath::Min(1.0, Elapsed / Stem.FadeS) : 1.0;
                Value = From + (Latched - From) * Alpha;
                bFading = Alpha < 1.0;
            }
            Out[I][B] = Value;
        }
    }
    return Out;
}

// A small dense solve (Gaussian elimination, partial pivoting); false when singular.
bool Solve(TArray<double> A, TArray<double> B, int32 N, TArray<double>& X)
{
    for (int32 C = 0; C < N; ++C)
    {
        int32 Pivot = C;
        for (int32 R = C + 1; R < N; ++R)
        {
            if (FMath::Abs(A[R * N + C]) > FMath::Abs(A[Pivot * N + C]))
            {
                Pivot = R;
            }
        }
        if (FMath::Abs(A[Pivot * N + C]) < 1e-12)
        {
            return false;
        }
        if (Pivot != C)
        {
            for (int32 K = 0; K < N; ++K)
            {
                Swap(A[C * N + K], A[Pivot * N + K]);
            }
            Swap(B[C], B[Pivot]);
        }
        for (int32 R = C + 1; R < N; ++R)
        {
            const double F = A[R * N + C] / A[C * N + C];
            for (int32 K = C; K < N; ++K)
            {
                A[R * N + K] -= F * A[C * N + K];
            }
            B[R] -= F * B[C];
        }
    }
    X.SetNumUninitialized(N);
    for (int32 R = N - 1; R >= 0; --R)
    {
        double Acc = B[R];
        for (int32 K = R + 1; K < N; ++K)
        {
            Acc -= A[R * N + K] * X[K];
        }
        X[R] = Acc / A[R * N + R];
    }
    return true;
}
} // namespace

FLoopFrames EngineLoop(const FWrittenStem& Stem, int32 WaveFrames, double SampleRate)
{
    // FSoundWaveProxyReader: times are floats; the seek truncates seconds times the rate, the loop start floors it, the
    // loop end truncates (start + duration) times the rate, clamped to the wave; a duration of zero or less loops it all.
    const float Rate = float(SampleRate);
    FLoopFrames Out;
    Out.Start = FMath::Clamp(int32(float(Stem.StartTimeS) * Rate), 0, WaveFrames);
    const float LoopStart = FMath::Max(0.f, float(Stem.LoopStartS));
    Out.LoopStart = FMath::Clamp(FMath::FloorToInt(LoopStart * Rate), 0, WaveFrames);
    if (Stem.LoopDurationS <= 0.0)
    {
        Out.LoopEnd = WaveFrames;
    }
    else
    {
        const float End = (LoopStart + float(Stem.LoopDurationS)) * Rate;
        Out.LoopEnd = FMath::Clamp(int32(End), Out.LoopStart + 1, WaveFrames);
    }
    return Out;
}

double EnginePeriodFrames(double PeriodS, double SampleRate)
{
    return double(float(PeriodS)) * SampleRate; // the literal is a float; FTime holds it as double seconds
}

FChecked ModelCheck(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames)
{
    FChecked Out;
    const int32 S = Score.States.Num(), K = Written.Stems.Num();
    const double SR = Score.SampleRate;

    // Wiring: what the reading found, stem by stem.
    {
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

    // The transition system.
    {
        auto Value = [&](int32 I, int32 Row) { return Written.Stems[I].Gains.IsValidIndex(Row) ? Written.Stems[I].Gains[Row] : 0.0; };
        auto Wanted = [&](int32 State, int32 I) { return Score.States.IsValidIndex(State) && Score.States[State].Gains.IsValidIndex(I) ? Score.States[State].Gains[I] : 0.0; };
        struct FConfig
        {
            TArray<int32> Rows; // each stem's latched row (INDEX_NONE: the Array Get's default-constructed 0)
            int32 Request = 0;
            int32 Parent = INDEX_NONE;
            FString Event;
        };
        auto KeyOf = [&](const FConfig& C)
        {
            FString Key = FString::FromInt(C.Request);
            for (const int32 R : C.Rows)
            {
                Key += TEXT(",") + FString::FromInt(R);
            }
            return Key;
        };
        auto Matches = [&](const FConfig& C, int32 State, int32* OutStem)
        {
            for (int32 I = 0; I < K; ++I)
            {
                if (FMath::Abs(Value(I, C.Rows[I]) - Wanted(State, I)) > GainTolerance)
                {
                    if (OutStem)
                    {
                        *OutStem = I;
                    }
                    return false;
                }
            }
            return true;
        };
        auto Tick = [&](const FConfig& C)
        {
            FConfig N = C;
            for (int32 I = 0; I < K; ++I)
            {
                const FWrittenStem& Stem = Written.Stems[I];
                const int32 Index = Stem.bIndexFromState ? C.Request : Stem.IndexDefault;
                if (Stem.bLatchOnClock && Stem.Gains.IsValidIndex(Index))
                {
                    N.Rows[I] = Index;
                }
            }
            return N;
        };
        auto Trace = [&](const TArray<FConfig>& All, int32 At)
        {
            TArray<FString> Steps;
            for (int32 C = At; C != INDEX_NONE && !All[C].Event.IsEmpty(); C = All[C].Parent)
            {
                Steps.Insert(All[C].Event, 0);
            }
            return Steps.Num() ? FString::Join(Steps, TEXT(", ")) : FString(TEXT("at the start"));
        };
        TArray<FConfig> All;
        TMap<FString, int32> Seen;
        FConfig Start;
        Start.Request = Written.StateDefault;
        for (int32 I = 0; I < K; ++I)
        {
            const FWrittenStem& Stem = Written.Stems[I];
            const int32 Index = Stem.bIndexFromState ? Written.StateDefault : Stem.IndexDefault;
            Start.Rows.Add(Stem.Gains.IsValidIndex(Index) ? Index : INDEX_NONE);
        }
        All.Add(Start);
        Seen.Add(KeyOf(Start), 0);
        constexpr int32 Limit = 200000;
        for (int32 Head = 0; Head < All.Num() && All.Num() < Limit; ++Head)
        {
            for (int32 R = 0; R <= S; ++R)
            {
                FConfig N;
                if (R < S)
                {
                    if (R == All[Head].Request)
                    {
                        continue;
                    }
                    N = All[Head];
                    N.Request = R;
                    N.Event = FString::Printf(TEXT("request %s"), *StateName(Score, R));
                }
                else
                {
                    N = Tick(All[Head]);
                    N.Event = TEXT("tick");
                }
                N.Parent = Head;
                const FString Key = KeyOf(N);
                if (!Seen.Contains(Key))
                {
                    Seen.Add(Key, All.Num());
                    All.Add(MoveTemp(N));
                }
            }
        }
        Out.Configurations = All.Num();
        const bool bComplete = All.Num() < Limit;

        TArray<FString> Missing;
        int32 InitialStem = INDEX_NONE;
        const bool bInitial = Matches(All[0], Score.Initial, &InitialStem);
        for (int32 State = 0; State < S; ++State)
        {
            bool bFound = false;
            for (const FConfig& C : All)
            {
                if (Matches(C, State, nullptr))
                {
                    bFound = true;
                    break;
                }
            }
            if (!bFound)
            {
                Missing.Add(StateName(Score, State));
            }
        }
        FString ReachDetail;
        if (!bInitial)
        {
            ReachDetail = FString::Printf(TEXT("it starts as no state: %s at %.3f where %s has %.3f"), *StemName(Score, InitialStem), Value(InitialStem, All[0].Rows[InitialStem]),
                                          *StateName(Score, Score.Initial), Wanted(Score.Initial, InitialStem));
        }
        if (Missing.Num())
        {
            ReachDetail += (ReachDetail.IsEmpty() ? TEXT("") : TEXT("; ")) + FString::Printf(TEXT("no sequence of requests and ticks reaches %s"), *FString::Join(Missing, TEXT(", ")));
        }
        Out.Add(TEXT("reach"), bComplete && bInitial && Missing.Num() == 0,
                ReachDetail.IsEmpty() ? FString::Printf(TEXT("starts as %s; all %d states reachable (%d configurations explored)"), *StateName(Score, Score.Initial), S, All.Num()) : ReachDetail);

        int32 BadConfig = INDEX_NONE, BadRequest = 0, BadStem = 0;
        for (int32 C = 0; C < All.Num() && BadConfig == INDEX_NONE; ++C)
        {
            for (int32 R = 0; R < S; ++R)
            {
                FConfig Asked = All[C];
                Asked.Request = R;
                int32 Stem = 0;
                if (!Matches(Tick(Asked), R, &Stem))
                {
                    BadConfig = C;
                    BadRequest = R;
                    BadStem = Stem;
                    break;
                }
            }
        }
        if (BadConfig == INDEX_NONE)
        {
            Out.Add(TEXT("response"), bComplete, bComplete ? FString::Printf(TEXT("from every one of the %d reachable configurations, every request is the whole mix of its state at the next tick"), All.Num())
                                                           : TEXT("the configurations outgrew the search; not proven"));
        }
        else
        {
            FConfig Asked = All[BadConfig];
            Asked.Request = BadRequest;
            const FConfig After = Tick(Asked);
            Out.Add(TEXT("response"), false, FString::Printf(TEXT("counterexample: %s, request %s, tick: %s is at %.3f, %s wants %.3f"), *Trace(All, BadConfig), *StateName(Score, BadRequest),
                                                             *StemName(Score, BadStem), Value(BadStem, After.Rows[BadStem]), *StateName(Score, BadRequest), Wanted(BadRequest, BadStem)));
        }
    }

    // Timing, in the engine's arithmetic.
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
        double Longest = 0.0;
        for (const FWrittenStem& Stem : Written.Stems)
        {
            Longest = FMath::Max(Longest, Stem.FadeS);
        }
        const double Room = (Quantum - BlockFrames) / SR;
        Out.Add(TEXT("fade"), Longest >= 0.0 && Longest <= Room + 1e-6 && FMath::Abs(Longest - Score.FadeSeconds()) <= 1e-4,
                FString::Printf(TEXT("crossfade %.3f s (the score's %.3f s); it ends before the next possible change %.3f s later"), Longest, Score.FadeSeconds(), Room));
    }
    {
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
        Out.Add(TEXT("headroom"), Db <= -1.0, FString::Printf(TEXT("worst case (every stem's peak at once) %.1f dBFS in %s; a crossfade is a convex mix of its ends"), Db, *StateName(Score, WorstState)));
    }
    return Out;
}

TArray<FRequest> Schedule(const McpMusicScore::FScore& Score, int32 BlockFrames, int32& OutFrames)
{
    TArray<FRequest> Out;
    const double Q = Score.QuantumFrames();
    TArray<int32> Order;
    for (int32 State = 0; State < Score.States.Num(); ++State)
    {
        if (State != Score.Initial)
        {
            Order.Add(State);
        }
    }
    if (Order.Num())
    {
        Order.Add(Score.Initial);
    }
    // Each request 0.37 of a quantum after a tick (off it), two quanta apart, so every change has its own quantum to land in.
    for (int32 I = 0; I < Order.Num(); ++I)
    {
        const int32 Frame = FMath::RoundToInt((1.0 + 2.0 * I + 0.37) * Q / BlockFrames) * BlockFrames;
        Out.Add({Frame, Order[I]});
    }
    int32 Longest = 0;
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        Longest = FMath::Max(Longest, Stem.LoopFrames);
    }
    const int32 AfterLast = Out.Num() ? Out.Last().Frame + FMath::RoundToInt(2.0 * Q) : FMath::RoundToInt(2.0 * Q);
    // Long enough to cross every loop's seam once, at most two and a half minutes.
    OutFrames = FMath::Min(FMath::Max(AfterLast, Longest + FMath::RoundToInt(Q)), FMath::RoundToInt(150.0 * Score.SampleRate));
    OutFrames = (OutFrames + BlockFrames - 1) / BlockFrames * BlockFrames;
    return Out;
}

FAudit Audit(const FWritten& Written, const McpMusicScore::FScore& Score, int32 BlockFrames, const TArray<FRequest>& Requests, const TArray<float>& Left,
             const TArray<float>& Right)
{
    FAudit Out;
    const int32 K = FMath::Min(Written.Stems.Num(), Score.Stems.Num());
    const int32 Frames = FMath::Min(Left.Num(), Right.Num());
    const double SR = Score.SampleRate;
    if (K == 0 || Frames < 4 * BlockFrames)
    {
        Out.Checked.Add(TEXT("played"), false, TEXT("the render is empty"));
        return Out;
    }
    TArray<FLoopFrames> Loops;
    for (int32 I = 0; I < K; ++I)
    {
        Loops.Add(EngineLoop(Written.Stems[I], Score.Stems[I].Frames, SR));
    }
    // Stem I's frame at output frame N (wave players start on the first block, with Lag frames of latency): a stem
    // already as played is read by output frame, imported PCM through the written loop.
    auto Position = [&](int32 I, int32 N) -> int32
    {
        if (N < 0)
        {
            return INDEX_NONE;
        }
        if (Score.Stems[I].bAsPlayed)
        {
            return N < Score.Stems[I].Left.Num() ? N : INDEX_NONE;
        }
        const FLoopFrames& L = Loops[I];
        int64 P = int64(L.Start) + N;
        if (P >= L.LoopEnd)
        {
            const int64 Length = FMath::Max(1, L.LoopEnd - L.LoopStart);
            P = L.LoopStart + (P - L.LoopStart) % Length;
        }
        return int32(P);
    };
    const TArray<TArray<double>> Predicted = PredictBlocks(Written, BlockFrames, SR, Requests, Frames);
    const int32 Blocks = Frames / BlockFrames;
    auto GainAt = [&](int32 I, int32 N)
    {
        N = FMath::Clamp(N, 0, Blocks * BlockFrames - 1);
        const int32 B = N / BlockFrames, M = N % BlockFrames;
        const double Prev = B > 0 ? Predicted[I][B - 1] : Predicted[I][0];
        return Prev + (Predicted[I][FMath::Min(B, Blocks - 1)] - Prev) * double(M) / BlockFrames;
    };

    // The latency: the lag (within a few blocks) at which the predicted mix best matches a second of the output where
    // the predicted mix is loud.
    int32 Lag = 0;
    {
        const int32 Span = FMath::Min(Frames / 4, FMath::RoundToInt(0.25 * SR));
        const int32 From = FMath::Min(Frames - Span - 1, 8 * BlockFrames);
        double Best = -1e300;
        for (int32 Try = -2 * BlockFrames; Try <= 4 * BlockFrames; ++Try)
        {
            double Dot = 0.0, Energy = 0.0;
            for (int32 N = From; N < From + Span; N += 2)
            {
                double Mix = 0.0;
                for (int32 I = 0; I < K; ++I)
                {
                    const int32 P = Position(I, N - Try);
                    if (P != INDEX_NONE)
                    {
                        Mix += GainAt(I, N) * (Score.Stems[I].Left[P] + Score.Stems[I].Right[P]);
                    }
                }
                Dot += Mix * (Left[N] + Right[N]);
                Energy += Mix * Mix;
            }
            const double Match = Energy > 0.0 ? Dot / FMath::Sqrt(Energy) : -1e300;
            if (Match > Best)
            {
                Best = Match;
                Lag = Try;
            }
        }
        Out.LatencyFrames = Lag;
    }

    // Gains window by window (four blocks each), by least squares over both channels, against what the same least
    // squares reads from the model's own mix (a gain ramping inside a window reads as its stem-energy weighted mean,
    // not its plain mean); each read is weighed by its precision.
    constexpr int32 PerWindow = 4;
    const int32 Windows = Blocks / PerWindow;
    TArray<TArray<double>> Measured, Weight, Expected;
    Measured.SetNum(K);
    Weight.SetNum(K);
    Expected.SetNum(K);
    for (int32 I = 0; I < K; ++I)
    {
        Measured[I].Init(0.0, Windows);
        Weight[I].Init(0.0, Windows);
        Expected[I].Init(0.0, Windows);
    }
    double ResidualEnergy = 0.0, TotalEnergy = 0.0;
    TArray<double> A, Bv, Bm, X, Xm;
    for (int32 Wn = 1; Wn < Windows; ++Wn)
    {
        A.Init(0.0, K * K);
        Bv.Init(0.0, K);
        Bm.Init(0.0, K);
        double WindowEnergy = 0.0;
        for (int32 N = Wn * PerWindow * BlockFrames; N < (Wn + 1) * PerWindow * BlockFrames; ++N)
        {
            for (int32 Channel = 0; Channel < 2; ++Channel)
            {
                double E[16];
                for (int32 I = 0; I < K && I < 16; ++I)
                {
                    const int32 P = Position(I, N - Lag);
                    E[I] = P == INDEX_NONE ? 0.0 : (Channel == 0 ? Score.Stems[I].Left[P] : Score.Stems[I].Right[P]);
                }
                const double Y = Channel == 0 ? Left[N] : Right[N];
                double Model = 0.0;
                for (int32 I = 0; I < K && I < 16; ++I)
                {
                    Model += GainAt(I, N) * E[I];
                }
                for (int32 I = 0; I < K && I < 16; ++I)
                {
                    Bv[I] += E[I] * Y;
                    Bm[I] += E[I] * Model;
                    for (int32 J = 0; J < K && J < 16; ++J)
                    {
                        A[I * K + J] += E[I] * E[J];
                    }
                }
                WindowEnergy += Y * Y;
            }
        }
        TotalEnergy += WindowEnergy;
        TArray<int32> Active;
        double Loudest = 0.0;
        for (int32 I = 0; I < K; ++I)
        {
            Loudest = FMath::Max(Loudest, A[I * K + I]);
        }
        for (int32 I = 0; I < K; ++I)
        {
            if (A[I * K + I] > 1e-6 * Loudest && A[I * K + I] > 1e-9)
            {
                Active.Add(I);
            }
        }
        const int32 Na = Active.Num();
        TArray<double> Aa, Ba, Bma;
        Aa.Init(0.0, Na * Na);
        Ba.Init(0.0, Na);
        Bma.Init(0.0, Na);
        for (int32 I = 0; I < Na; ++I)
        {
            Ba[I] = Bv[Active[I]];
            Bma[I] = Bm[Active[I]];
            for (int32 J = 0; J < Na; ++J)
            {
                Aa[I * Na + J] = A[Active[I] * K + Active[J]];
            }
        }
        if (Na == 0 || !Solve(Aa, Ba, Na, X) || !Solve(Aa, Bma, Na, Xm))
        {
            ResidualEnergy += WindowEnergy;
            continue;
        }
        // The residual: what the fitted gains leave over (|y|^2 - 2 g.b + g A g, the normal equations' own terms).
        double Fit = 0.0;
        for (int32 I = 0; I < Na; ++I)
        {
            Fit += 2.0 * X[I] * Ba[I];
            for (int32 J = 0; J < Na; ++J)
            {
                Fit -= X[I] * Aa[I * Na + J] * X[J];
            }
        }
        const double Left_ = FMath::Max(0.0, WindowEnergy - Fit);
        ResidualEnergy += Left_;
        // Each gain's precision: the residual's variance over the inverse normal matrix's diagonal (stems that sound
        // alike in a window, a kick under a bass, read each other's codec error and weigh little there).
        const double Variance = FMath::Max(Left_ / FMath::Max(1, 2 * PerWindow * BlockFrames - Na), 1e-12 * WindowEnergy / (2 * PerWindow * BlockFrames) + 1e-30);
        for (int32 I = 0; I < Na; ++I)
        {
            TArray<double> Unit, Column;
            Unit.Init(0.0, Na);
            Unit[I] = 1.0;
            if (!Solve(Aa, Unit, Na, Column) || Column[I] <= 0.0)
            {
                continue;
            }
            Measured[Active[I]][Wn] = X[I];
            Expected[Active[I]][Wn] = Xm[I];
            Weight[Active[I]][Wn] = 1.0 / (Variance * Column[I]);
        }
    }
    Out.ResidualShare = TotalEnergy > 0.0 ? ResidualEnergy / TotalEnergy : 1.0;
    // The gains against the model, each window weighted by its gain's precision; the worst window read to 0.01 or
    // better is named.
    double WorstGain = 0.0, WorstAt = 0.0, SumSq = 0.0, SumW = 0.0;
    int32 WorstStem = 0;
    for (int32 Wn = 1; Wn < Windows; ++Wn)
    {
        for (int32 I = 0; I < K; ++I)
        {
            if (Weight[I][Wn] <= 0.0)
            {
                continue;
            }
            const double Error = Measured[I][Wn] - Expected[I][Wn];
            SumSq += Weight[I][Wn] * Error * Error;
            SumW += Weight[I][Wn];
            if (Weight[I][Wn] >= 1e4 && FMath::Abs(Error) > WorstGain)
            {
                WorstGain = FMath::Abs(Error);
                WorstStem = I;
                WorstAt = Wn * PerWindow * BlockFrames / SR;
            }
        }
    }
    const double GainRms = SumW > 0.0 ? FMath::Sqrt(SumSq / SumW) : 1.0;
    Out.WorstGainError = WorstGain;

    // Where each change landed: the model's gains moved by whole blocks, the shift that best explains the output from
    // just before the tick to the fade's end.
    const TArray<int32> TickFrames = Ticks(EnginePeriodFrames(Written.PeriodS, SR), BlockFrames, Frames);
    TArray<FString> Landings;
    double WorstLanding = 0.0;
    bool bAllLanded = Requests.Num() > 0 || Score.States.Num() <= 1;
    for (const FRequest& Request : Requests)
    {
        int32 Tick = INDEX_NONE;
        for (const int32 T : TickFrames)
        {
            if (T >= Request.Frame)
            {
                Tick = T;
                break;
            }
        }
        if (Tick == INDEX_NONE || Tick >= Frames)
        {
            continue;
        }
        const int32 TickWindow = Tick / BlockFrames / PerWindow;
        const int32 Span = FMath::CeilToInt(Score.FadeSeconds() * SR / BlockFrames / PerWindow) + 3;
        int32 BestShift = 0;
        double BestCost = 1e300;
        bool bAny = false;
        constexpr int32 Reach = 24;
        const int32 RegionFrom = FMath::Max(0, (TickWindow - 3) * PerWindow * BlockFrames);
        const int32 RegionTo = FMath::Min(Frames, (TickWindow + Span) * PerWindow * BlockFrames);
        for (int32 Shift = -Reach; Shift <= Reach; ++Shift)
        {
            // The output's residual against the whole predicted mix with the gains moved by Shift blocks: the
            // likeliest landing is the shift that leaves least.
            double Cost = 0.0;
            int32 Used = 0;
            for (int32 N = RegionFrom; N < RegionTo; ++N)
            {
                double L = 0.0, R = 0.0;
                for (int32 I = 0; I < K; ++I)
                {
                    const int32 P = Position(I, N - Lag);
                    if (P != INDEX_NONE)
                    {
                        const double G = GainAt(I, N - Shift * BlockFrames);
                        L += G * Score.Stems[I].Left[P];
                        R += G * Score.Stems[I].Right[P];
                    }
                }
                Cost += FMath::Square(Left[N] - L) + FMath::Square(Right[N] - R);
                ++Used;
            }
            if (Used > 0 && Cost < BestCost)
            {
                BestCost = Cost;
                BestShift = Shift;
                bAny = true;
            }
        }
        const double Ms = 1000.0 * BestShift * BlockFrames / SR;
        WorstLanding = FMath::Max(WorstLanding, FMath::Abs(Ms));
        bAllLanded = bAllLanded && bAny && FMath::Abs(BestShift) <= 1;
        Landings.Add(FString::Printf(TEXT("%s asked at %.3f s landed at the tick %.3f s (%+.0f ms)"), *StateName(Score, Request.State), Request.Frame / SR, Tick / SR, Ms));
    }
    Out.WorstLandingMs = WorstLanding;

    // The played tempo and phase, by the beat tracker on the render.
    TArray<float> Mono;
    Mono.SetNumUninitialized(Frames);
    float Peak = 0.f;
    for (int32 N = 0; N < Frames; ++N)
    {
        Mono[N] = 0.5f * (Left[N] + Right[N]);
        Peak = FMath::Max(Peak, FMath::Max(FMath::Abs(Left[N]), FMath::Abs(Right[N])));
    }
    Out.PeakDb = 20.0 * FMath::LogX(10.0, FMath::Max(double(Peak), 1e-12));
    McpBeatTrack::FOptions Options;
    Options.BeatsPerBar = Score.BeatsPerBar;
    const McpBeatTrack::FBeats Played = McpBeatTrack::Track(Mono, SR, Options);
    Out.PlayedBpm = Played.Bpm;
    const double Wanted = Score.Bpm();
    double Level = 1.0;
    for (const double Each : {1.0, 2.0, 0.5, 1.5, 2.0 / 3.0})
    {
        if (Played.bValid && FMath::Abs(Played.Bpm / (Wanted * Each) - 1.0) < FMath::Abs(Played.Bpm / (Wanted * Level) - 1.0))
        {
            Level = Each;
        }
    }
    const double TempoError = Played.bValid ? FMath::Abs(Played.Bpm / (Wanted * Level) - 1.0) : 1.0;
    // The beats against the clock's grid in output time (the music's downbeat is at the first frame, plus the latency).
    TArray<double> Offsets;
    const double BeatFrames = Score.BarFrames / FMath::Max(1, Score.BeatsPerBar) / Level;
    for (const double Beat : Played.Beats)
    {
        const double At = Beat * SR - Lag;
        Offsets.Add(FMath::Abs(At - FMath::RoundToDouble(At / BeatFrames) * BeatFrames) / SR * 1000.0);
    }
    Offsets.Sort();
    const double PhaseMs = Offsets.Num() ? Offsets[Offsets.Num() / 2] : 1e9;

    int32 Seams = 0;
    for (int32 I = 0; I < K; ++I)
    {
        const int64 Length = FMath::Max(1, Loops[I].LoopEnd - Loops[I].LoopStart);
        Seams = FMath::Max(Seams, int32((int64(Loops[I].Start) + Frames - Lag - Loops[I].LoopStart) / Length));
    }
    Out.SeamsCrossed = Seams;

    FChecked& C = Out.Checked;
    C.Add(TEXT("latency"), FMath::Abs(Lag) <= BlockFrames, FMath::Abs(Lag) <= BlockFrames ? FString::Printf(TEXT("the stems play from the first block (lag %d frames)"), Lag)
                                                                                       : FString::Printf(TEXT("the stems lag the graph by %d frames (%.1f ms)"), Lag, 1000.0 * Lag / SR));
    C.Add(TEXT("transitions"), bAllLanded, Landings.Num() ? FString::Join(Landings, TEXT("; ")) : TEXT("no state change in the score to play"));
    C.Add(TEXT("gains"), GainRms <= 0.02, FString::Printf(TEXT("the stems' gains, window by window (%d blocks), %.4f RMS from the model (precision weighted); worst read to 0.01: %.3f, %s at %.2f s"), PerWindow,
                                                          GainRms, WorstGain, *StemName(Score, WorstStem), WorstAt));
    C.Add(TEXT("residual"), Out.ResidualShare <= 0.01, FString::Printf(TEXT("the stems at their loop positions explain all but %.4f%% of the output's energy over %.1f s, across %d loop seams"),
                                                                       100.0 * Out.ResidualShare, Frames / SR, Seams));
    C.Add(TEXT("tempo"), TempoError <= 0.001 && PhaseMs <= 5.0,
          FString::Printf(TEXT("played at %.3f BPM by the beat tracker (the score's %.3f%s), beats a median %.2f ms off the clock's grid"), Played.Bpm, Wanted,
                          Level == 1.0 ? TEXT("") : *FString::Printf(TEXT(" at %.2f times its metrical level"), Level), PhaseMs));
    C.Add(TEXT("headroom"), Out.PeakDb <= -1.0, FString::Printf(TEXT("peak %.1f dBFS"), Out.PeakDb));
    return Out;
}
} // namespace McpMusicCheck
