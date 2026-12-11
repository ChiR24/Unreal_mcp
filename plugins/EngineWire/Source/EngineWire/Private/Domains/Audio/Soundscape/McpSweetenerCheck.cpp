// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweeteners.h"

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"
#include "Math/RandomStream.h"
#include "Sound/SoundWave.h"

#if MCP_HAS_SWEETENERS
#include "MetasoundArrayRandomNode.h"
#endif

namespace McpSweeteners
{
int32 EffectiveNoRepeats(int32 NoRepeats, int32 Count)
{
    if (Count <= 2)
    {
        return 0;
    }
    return NoRepeats == -1 ? Count / 2 : FMath::Clamp(NoRepeats, 0, Count / 2);
}

TArray<int32> Seeds(int32 Base, int32 Count)
{
    // SplitMix64 of (base, index), kept to 31 bits; a collision moves on to the next index of the stream.
    TArray<int32> Out;
    uint64 State = uint64(uint32(Base)) * 0x9E3779B97F4A7C15ull;
    while (Out.Num() < Count)
    {
        uint64 Z = (State += 0x9E3779B97F4A7C15ull);
        Z = (Z ^ (Z >> 30)) * 0xBF58476D1CE4E5B9ull;
        Z = (Z ^ (Z >> 27)) * 0x94D049BB133111EBull;
        Z ^= Z >> 31;
        const int32 Seed = int32(Z & 0x7FFFFFFFull);
        if (!Out.Contains(Seed))
        {
            Out.Add(Seed);
        }
    }
    return Out;
}

void CheckGraph(const FWritten& W, const FSpec& Spec, McpMusicCheck::FChecked& C)
{
    TArray<FString> Asked;
    for (const McpMusicScore::FStem& Each : Spec.Sounds)
    {
        Asked.Add(Each.Wave ? Each.Wave->GetPathName() : Each.Path);
    }
    const float P = float(Spec.Probability());
    C.Add(TEXT("source"), W.bStereo && !W.bOneShot, FString::Printf(TEXT("a %s %s source"), W.bStereo ? TEXT("stereo") : TEXT("non-stereo"), W.bOneShot ? TEXT("one-shot") : TEXT("looping")));
    C.Add(TEXT("seed"), W.bHasSeed && W.bCoinSeeded && W.bPickSeeded && !W.bShared,
          FString::Printf(TEXT("the Int32 input Seed %s the coin and %s the picker, whose shared state is %s"), W.bCoinSeeded ? TEXT("seeds") : TEXT("does not seed"),
                          W.bPickSeeded ? TEXT("seeds") : TEXT("does not seed"), W.bShared ? TEXT("on (emitters would share one sequence)") : TEXT("off")));
    C.Add(TEXT("clock"), W.Clocks == 1 && W.bClockOnPlay && float(W.PeriodS) == float(Spec.PeriodS),
          FString::Printf(TEXT("%d Trigger Repeat%s, %s On Play, every %.6f s (asked %.6f)"), W.Clocks, W.Clocks == 1 ? TEXT("") : TEXT("s"), W.bClockOnPlay ? TEXT("started by") : TEXT("not started by"),
                          W.PeriodS, Spec.PeriodS));
    C.Add(TEXT("coin"), W.bCoinOnClock && float(W.Probability) == P,
          FString::Printf(TEXT("a Trigger Filter %s the clock lets a tick through with p %.6f (asked %.6f, %.2f a minute)"), W.bCoinOnClock ? TEXT("on") : TEXT("off"), W.Probability, double(P), Spec.RatePerMinute));
    const bool bWeights = Spec.Weights.Num() ? W.Weights == Spec.Weights : W.Weights.Num() == 0;
    C.Add(TEXT("picker"), W.bPickOnHeads && W.Waves == Asked && bWeights && W.NoRepeats == Spec.NoRepeats,
          FString::Printf(TEXT("a wave Random Get %s heads over %d one-shots (%d asked)%s, no-repeat order %d (asked %d)"), W.bPickOnHeads ? TEXT("on") : TEXT("off"), W.Waves.Num(), Asked.Num(),
                          bWeights ? TEXT(", the weights asked") : TEXT(", other weights"), W.NoRepeats, Spec.NoRepeats));
    C.Add(TEXT("player"), W.bPlayOnPick && W.bWaveFromPick && !W.bLoop && W.bLeft && W.bRight,
          FString::Printf(TEXT("a Wave Player %s each pick and plays %s, %s, into %s"), W.bPlayOnPick ? TEXT("started by") : TEXT("not started by"), W.bWaveFromPick ? TEXT("the wave picked") : TEXT("another wave"),
                          W.bLoop ? TEXT("looping") : TEXT("once"), W.bLeft && W.bRight ? TEXT("both outputs") : TEXT("not both outputs")));
    if (W.Notes.Num())
    {
        C.Add(TEXT("reading"), false, FString::Join(W.Notes, TEXT("; ")));
    }
}

#if MCP_HAS_SWEETENERS
TArray<int32> Draws(const FWritten& Written, int32 Count, int32 Seed, int32 Ticks)
{
    // The Trigger Filter seeds its stream with Seed and draws FRandRange(min float, 1) on every tick, heads when it
    // is at most the probability (a float); the Random Get makes its picker with Seed, weights and order on its first
    // Next and draws once an event.
    TArray<int32> Out;
    Out.Init(INDEX_NONE, FMath::Max(0, Ticks));
    FRandomStream Coin;
    Coin.Initialize(Seed);
    Coin.Reset();
    const float P = float(Written.Probability);
    TOptional<Metasound::FArrayRandomGet> Pick;
    for (int32 T = 0; T < Out.Num() && Count > 0; ++T)
    {
        if (Coin.FRandRange(TNumericLimits<float>::Min(), 1.0f) <= P)
        {
            if (!Pick.IsSet())
            {
                Pick.Emplace(Seed, Count, Written.Weights, Written.NoRepeats);
            }
            Out[T] = Pick->NextValue();
        }
    }
    return Out;
}

TArray<FEvent> Replay(const FWritten& Written, int32 Count, int32 Seed, int32 BlockFrames, double SampleRate, int32 Frames)
{
    const TArray<int32> Ticks = McpMusicCheck::Ticks(McpMusicCheck::EnginePeriodFrames(Written.PeriodS, SampleRate), BlockFrames, Frames);
    const TArray<int32> Drawn = Draws(Written, Count, Seed, Ticks.Num());
    TArray<FEvent> Out;
    for (int32 T = 0; T < Ticks.Num(); ++T)
    {
        if (Drawn[T] != INDEX_NONE && Ticks[T] < Frames)
        {
            Out.Add({Ticks[T], Drawn[T]});
        }
    }
    return Out;
}

namespace
{
// The output against one one-shot from frame At over Length frames: its least-squares gain and
// the energy it leaves.
void Fit(const TArray<float>& Left, const TArray<float>& Right, const McpMusicScore::FStem& Sound, int32 At, int32 Length, double& OutGain, double& OutLeft)
{
    double Cross = 0.0, Own = 0.0, Energy = 0.0;
    for (int32 N = 0; N < Length && At + N < Left.Num(); ++N)
    {
        const double WL = N < Sound.Left.Num() ? Sound.Left[N] : 0.0, WR = N < Sound.Right.Num() ? Sound.Right[N] : 0.0;
        Cross += Left[At + N] * WL + Right[At + N] * WR;
        Own += WL * WL + WR * WR;
        Energy += double(Left[At + N]) * Left[At + N] + double(Right[At + N]) * Right[At + N];
    }
    OutGain = Own > 0.0 ? Cross / Own : 0.0;
    OutLeft = FMath::Max(0.0, Energy - OutGain * Cross);
}
} // namespace

FHeard Hear(const FWritten& Written, const FSpec& Spec, int32 Seed, int32 BlockFrames, const TArray<float>& Left, const TArray<float>& Right)
{
    FHeard Out;
    const int32 Frames = Left.Num(), K = Spec.Sounds.Num();
    const double SR = K ? Spec.Sounds[0].SampleRate : 48000.0;
    const TArray<FEvent> Events = Replay(Written, K, Seed, BlockFrames, SR, Frames);
    Out.Events = Events.Num();
    // The prediction: each one-shot from its tick until it ends or the next event restarts the one Wave Player.
    TArray<float> PL, PR;
    PL.Init(0.f, Frames);
    PR.Init(0.f, Frames);
    TArray<FString> Misheard;
    const int32 Reach = 2 * BlockFrames;
    for (int32 E = 0; E < Events.Num(); ++E)
    {
        const FEvent& Ev = Events[E];
        const McpMusicScore::FStem& Sound = Spec.Sounds[Ev.Sound];
        const int32 End = FMath::Min3(Frames, Ev.Frame + Sound.Left.Num(), E + 1 < Events.Num() ? Events[E + 1].Frame : Frames);
        for (int32 N = Ev.Frame; N < End; ++N)
        {
            PL[N] = Sound.Left[N - Ev.Frame];
            PR[N] = Sound.Right[N - Ev.Frame];
        }
        const int32 Length = End - Ev.Frame;
        if (Length <= 0)
        {
            continue;
        }
        // Where it starts: the offset within two blocks whose window best correlates with the one-shot's onset.
        const int32 Window = FMath::Min(Length, 4096);
        int32 Offset = 0;
        double Best = -1.0;
        for (int32 D = -Reach; D <= Reach; ++D)
        {
            double Cross = 0.0, Mine = 0.0, Its = 0.0;
            for (int32 N = 0; N < Window; ++N)
            {
                const int32 At = Ev.Frame + D + N;
                const double L = At >= 0 && At < Frames ? Left[At] : 0.0, R = At >= 0 && At < Frames ? Right[At] : 0.0;
                Cross += L * Sound.Left[N] + R * Sound.Right[N];
                Mine += L * L + R * R;
                Its += double(Sound.Left[N]) * Sound.Left[N] + double(Sound.Right[N]) * Sound.Right[N];
            }
            const double Score = Mine > 0.0 && Its > 0.0 ? Cross / FMath::Sqrt(Mine * Its) : 0.0;
            if (Score > Best)
            {
                Best = Score;
                Offset = D;
            }
        }
        Out.WorstOffsetFrames = FMath::Max(Out.WorstOffsetFrames, double(FMath::Abs(Offset)));
        // Which it is: the one-shot that, at that offset and its best gain, leaves the least of the output. One that fits
        // as well as the predicted one (two one-shots of the same audio) cannot be told from it: a tie, not a mishearing.
        int32 Heard = INDEX_NONE;
        double Least = 1e300, HeardGain = 0.0, PredictedRest = 1e300, PredictedGain = 0.0;
        for (int32 J = 0; J < K; ++J)
        {
            double Gain = 0.0, Rest = 0.0;
            Fit(Left, Right, Spec.Sounds[J], FMath::Max(0, Ev.Frame + Offset), Length, Gain, Rest);
            if (J == Ev.Sound)
            {
                PredictedRest = Rest;
                PredictedGain = Gain;
            }
            if (Rest < Least)
            {
                Least = Rest;
                Heard = J;
                HeardGain = Gain;
            }
        }
        const bool bTie = Heard != Ev.Sound && PredictedRest <= Least + 1e-6 * Least + 1e-12;
        if (Heard == Ev.Sound || bTie)
        {
            ++Out.Identified;
            Out.Ambiguous += bTie ? 1 : 0;
            Out.WorstGainError = FMath::Max(Out.WorstGainError, FMath::Abs((bTie ? PredictedGain : HeardGain) - 1.0));
        }
        else if (Misheard.Num() < 4)
        {
            Misheard.Add(FString::Printf(TEXT("%.3f s: heard %s for %s"), Ev.Frame / SR, *FPaths::GetBaseFilename(Heard != INDEX_NONE ? Spec.Sounds[Heard].Path : FString(TEXT("nothing"))),
                                         *FPaths::GetBaseFilename(Sound.Path)));
        }
    }
    double Rest = 0.0, Energy = 0.0, Before = 0.0, Peak = 0.0;
    const int32 First = Events.Num() ? Events[0].Frame : Frames;
    for (int32 N = 0; N < Frames; ++N)
    {
        Rest += FMath::Square(double(Left[N]) - PL[N]) + FMath::Square(double(Right[N]) - PR[N]);
        Energy += double(Left[N]) * Left[N] + double(Right[N]) * Right[N];
        Peak = FMath::Max(Peak, double(FMath::Max(FMath::Abs(Left[N]), FMath::Abs(Right[N]))));
        if (N < First)
        {
            Before = FMath::Max(Before, double(FMath::Max(FMath::Abs(Left[N]), FMath::Abs(Right[N]))));
        }
    }
    // A silent render of a silent prediction is explained whole; output the prediction lacks is not.
    Out.ResidualShare = Energy > 0.0 ? Rest / Energy : (Rest > 0.0 ? 1.0 : 0.0);
    Out.PeakDb = 20.0 * FMath::LogX(10.0, FMath::Max(Peak, 1e-12));
    McpMusicCheck::FChecked& C = Out.Checked;
    const FString At = FString::Printf(TEXT("seed %d"), Seed);
    // With no event at this seed in the render, identity, timing and gain are not measured: inconclusive (a longer render
    // measures them), not contradicted; the residual and the silence still hold the render to the silent prediction.
    const bool bMeasured = Out.Events > 0;
    const FString None = FString::Printf(TEXT("%s: inconclusive, the replay places no event in %.1f s to measure (give a longer auditSeconds)"), *At, Frames / SR);
    C.Add(TEXT("events"), bMeasured, bMeasured ? FString::Printf(TEXT("%s: the replay places %d events in %.1f s"), *At, Out.Events, Frames / SR) : None);
    // Every event the best fit or tied with it; and at least one told apart from every other one-shot, so identity is measured.
    C.Add(TEXT("identity"), bMeasured && Out.Identified == Out.Events && Out.Ambiguous < Out.Events,
          !bMeasured        ? None
          : Misheard.Num()  ? FString::Join(Misheard, TEXT("; "))
                            : FString::Printf(TEXT("%s: each of %d events is heard as the one-shot predicted (the best fit of all %d)%s"), *At, Out.Events, K,
                                              Out.Ambiguous ? *FString::Printf(TEXT("; %d of them fit another one-shot as well (the same audio), which no fit tells apart%s"), Out.Ambiguous,
                                                                               Out.Ambiguous == Out.Events ? TEXT(": inconclusive") : TEXT(""))
                                                            : TEXT("")));
    C.Add(TEXT("timing"), bMeasured && Out.WorstOffsetFrames == 0.0, bMeasured ? FString::Printf(TEXT("%s: every event starts on its tick, worst %.0f frames off"), *At, Out.WorstOffsetFrames) : None);
    C.Add(TEXT("gain"), bMeasured && Out.WorstGainError <= 0.01, bMeasured ? FString::Printf(TEXT("%s: each one-shot at unit gain, worst %.4f off"), *At, Out.WorstGainError) : None);
    C.Add(TEXT("residual"), Out.ResidualShare <= 0.01, FString::Printf(TEXT("%s: the replay explains all but %.4f%% of the output's energy"), *At, 100.0 * Out.ResidualShare));
    C.Add(TEXT("silence"), Before <= 1e-5, FString::Printf(TEXT("%s: before the first event (%.3f s) the output peaks at %.1f dBFS"), *At, First / SR, 20.0 * FMath::LogX(10.0, FMath::Max(Before, 1e-12))));
    C.Add(TEXT("headroom"), Out.PeakDb <= -1.0, FString::Printf(TEXT("%s: peak %.1f dBFS"), *At, Out.PeakDb));
    return Out;
}
#endif
} // namespace McpSweeteners
