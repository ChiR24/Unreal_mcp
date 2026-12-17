// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"

namespace McpMusicCheck
{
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

int32 StateCount(const FWritten& Written)
{
    int32 Count = INDEX_NONE;
    for (const FWrittenStem& Stem : Written.Stems)
    {
        if (Stem.bIndexFromState)
        {
            Count = Count == INDEX_NONE ? Stem.Gains.Num() : FMath::Min(Count, Stem.Gains.Num());
        }
    }
    return FMath::Max(Count, 0);
}

bool ClockDrives(const FWritten& Written, FString& OutError)
{
    const bool bPeriod = FMath::IsFinite(Written.PeriodS) && Written.PeriodS > 0.0;
    if (Written.Clocks != 1 || !Written.bClockOnPlay || !bPeriod)
    {
        OutError = FString::Printf(TEXT("The graph keeps no quantum: it needs one clock, started by On Play, with a positive period set on it (it has %d clock%s%s%s)."), Written.Clocks,
                                   Written.Clocks == 1 ? TEXT("") : TEXT("s"), Written.bClockOnPlay ? TEXT("") : TEXT(", none started by On Play"),
                                   Written.Clocks == 1 && !bPeriod ? TEXT(", whose period is fed by another node or is not positive") : TEXT(""));
        return false;
    }
    for (int32 I = 0; I < Written.Stems.Num(); ++I)
    {
        if (Written.Stems[I].bIndexFromState && !Written.Stems[I].bLatchOnClock)
        {
            OutError = FString::Printf(TEXT("Stem %d's gain table reads State but does not latch on the clock: a state set now would not land on the quantum."), I);
            return false;
        }
    }
    return true;
}

double EnginePeriodFrames(double PeriodS, double SampleRate)
{
    return double(float(PeriodS)) * SampleRate; // the literal is a float; FTime holds it as double seconds
}

int32 MaxProofFrames(const McpMusicScore::FScore& Score, int32 BlockFrames)
{
    // mcp-cap: bound proofSeconds (one render's output is held whole, beside one per stem: at most MaxProofSeconds and
    // MaxProofBytes; Provable refuses a schedule past it, and the seams past it are reported as crossed or not)
    const double Bytes = double(MaxProofBytes) / ((1.0 + Score.Stems.Num()) * 2.0 * sizeof(float));
    const int32 Block = FMath::Max(1, BlockFrames);
    return int32(FMath::FloorToDouble(FMath::Min(MaxProofSeconds * Score.SampleRate, Bytes) / Block)) * Block;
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
    // Long enough to cross every loop's seam once, at most MaxProofFrames (Provable refuses a schedule whose last change
    // does not fit).
    const int32 Wanted = FMath::Max(AfterLast, Longest + FMath::RoundToInt(Q));
    OutFrames = FMath::Min((Wanted + BlockFrames - 1) / BlockFrames * BlockFrames, MaxProofFrames(Score, BlockFrames));
    return Out;
}

bool Provable(const McpMusicScore::FScore& Score, int32 BlockFrames, bool bFade, FString& OutError)
{
    const double Q = Score.QuantumFrames(), SR = Score.SampleRate, BeatS = Score.BarFrames / FMath::Max(1, Score.BeatsPerBar) / SR;
    const double Room = (Q - BlockFrames) / SR;
    if (bFade && Score.FadeSeconds() > Room + 1e-6)
    {
        OutError = FString::Printf(TEXT("A %.3f s crossfade does not end a %d-frame block before the next change can land %.3f s later: give crossfadeBeats of at most %.3f."),
                                   Score.FadeSeconds(), BlockFrames, Q / SR, BeatS > 0.0 ? Room / BeatS : 0.0);
        return false;
    }
    // The last request as Schedule places it (every state but the first, then the first again), in double: a quantum of
    // phrases times 64 states runs past an int32 of frames, which Schedule then never sees.
    const int32 Requests = Score.States.Num() > 1 ? Score.States.Num() : 0;
    const double Block = FMath::Max(1, BlockFrames);
    const double LastEnds = Requests > 0 ? FMath::RoundToDouble((2.0 * Requests - 0.63) * Q / Block) * Block + 2.0 * Q : 0.0;
    const int32 Most = MaxProofFrames(Score, BlockFrames);
    if (LastEnds > Most)
    {
        const bool bBytes = Most < FMath::FloorToDouble(MaxProofSeconds * SR / Block) * Block;
        OutError = FString::Printf(TEXT("The proof requests each of the %d states two quanta (%.1f s) apart, so its last change and fade end %.1f s in, past the %.1f s one render plays%s: ")
                                   TEXT("give fewer states or a shorter quantum%s."), Score.States.Num(), 2.0 * Q / SR, LastEnds / SR, Most / SR,
                                   bBytes ? *FString::Printf(TEXT(" (the score and its %d stems at %.0f Hz hold 1 GiB of samples by then)"), Score.Stems.Num(), SR) : TEXT(""),
                                   bBytes ? TEXT(", or fewer stems or a lower sample rate") : TEXT(""));
        return false;
    }
    return true;
}
} // namespace McpMusicCheck
