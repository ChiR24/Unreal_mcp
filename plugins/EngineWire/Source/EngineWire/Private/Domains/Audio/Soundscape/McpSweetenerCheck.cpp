// Copyright (c) 2025 EngineWire Contributors

// The sweeteners' seeds and replay, and what a render at one seed is heard to hold against its replay (Hear): where each
// predicted event starts, which one-shot fits it and at what gain, how much of the output the prediction explains, and
// the silence before the first event. A rule with nothing in the render to read it from is not measured (FRules), not
// passed and not missed.

#include "Domains/Audio/Soundscape/McpSweeteners.h"

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"
#include "Math/RandomStream.h"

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
// The onset searches one render may spend, in multiply-adds (a few seconds of a worker). An onset that matches at its
// tick needs none, so a render that plays as replayed spends nothing; past this, an onset that does not match is left
// unlocated (its timing not measured) rather than searched.
constexpr int64 SearchBudget = int64(1) << 31; // mcp-cap: bound timing (an onset past it is reported unlocated, not passed)

// A normalized correlation this close to 1 is the one-shot itself at that offset (float rounding apart): no other offset
// can correlate better.
constexpr double ExactOnset = 1.0 - 1e-9;

// The output against one one-shot from frame At over Length frames: its least-squares gain and the energy it leaves.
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

// The output from At against the one-shot's first Window frames, whose energy is Its: their normalized correlation.
double Correlation(const TArray<float>& Left, const TArray<float>& Right, const McpMusicScore::FStem& Sound, int32 At, int32 Window, double Its)
{
    double Cross = 0.0, Mine = 0.0;
    for (int32 N = 0; N < Window; ++N)
    {
        const int32 I = At + N;
        const double L = I >= 0 && I < Left.Num() ? Left[I] : 0.0, R = I >= 0 && I < Right.Num() ? Right[I] : 0.0;
        Cross += L * Sound.Left[N] + R * Sound.Right[N];
        Mine += L * L + R * R;
    }
    return Mine > 0.0 && Its > 0.0 ? Cross / FMath::Sqrt(Mine * Its) : 0.0;
}

bool Within(double Rest, double Best) { return Rest <= Best + 1e-6 * Best + 1e-12; }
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
    int64 Spent = 0;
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
        // Where it starts: at its tick when its onset matches there; otherwise the offset within two blocks whose window
        // best correlates with the onset, while the search budget lasts. One whose onset is silent, heard nowhere near,
        // or not searched is not located.
        const int32 Window = FMath::Min(Length, 4096);
        double Its = 0.0;
        for (int32 N = 0; N < Window; ++N)
        {
            Its += double(Sound.Left[N]) * Sound.Left[N] + double(Sound.Right[N]) * Sound.Right[N];
        }
        int32 Offset = 0;
        double Best = Correlation(Left, Right, Sound, Ev.Frame, Window, Its);
        bool bLocated = Best >= ExactOnset;
        const int64 Cost = int64(2 * Reach) * Window;
        if (!bLocated && Its > 0.0 && Spent + Cost <= SearchBudget)
        {
            Spent += Cost;
            for (int32 D = -Reach; D <= Reach; ++D)
            {
                const double Score = D == 0 ? Best : Correlation(Left, Right, Sound, Ev.Frame + D, Window, Its);
                Offset = Score > Best ? D : Offset;
                Best = FMath::Max(Best, Score);
            }
            bLocated = Best > 0.0;
        }
        Out.Untimed += bLocated ? 0 : 1;
        Out.WorstOffsetFrames = bLocated ? FMath::Max(Out.WorstOffsetFrames, double(FMath::Abs(Offset))) : Out.WorstOffsetFrames;
        // Which it is: the predicted one-shot must fit as well as the best of all (the least of the output left at that
        // offset and its best gain). Another that fits as well as the predicted one (the same audio) cannot be told from
        // it, whichever of them is predicted: ambiguous, not misheard.
        double Least = 1e300, PredictedRest = 1e300, PredictedGain = 0.0;
        int32 Heard = INDEX_NONE;
        TArray<double, TInlineAllocator<16>> Rests;
        for (int32 J = 0; J < K; ++J)
        {
            double Gain = 0.0, Rest = 0.0;
            Fit(Left, Right, Spec.Sounds[J], FMath::Max(0, Ev.Frame + Offset), Length, Gain, Rest);
            Rests.Add(Rest);
            PredictedRest = J == Ev.Sound ? Rest : PredictedRest;
            PredictedGain = J == Ev.Sound ? Gain : PredictedGain;
            Heard = Rest < Least ? J : Heard;
            Least = FMath::Min(Least, Rest);
        }
        if (Within(PredictedRest, Least))
        {
            bool bAmbiguous = false;
            for (int32 J = 0; J < K; ++J)
            {
                bAmbiguous = bAmbiguous || (J != Ev.Sound && Within(Rests[J], PredictedRest));
            }
            ++Out.Identified;
            Out.Ambiguous += bAmbiguous ? 1 : 0;
            Out.WorstGainError = FMath::Max(Out.WorstGainError, FMath::Abs(PredictedGain - 1.0));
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
    FRules& C = Out.Checked;
    const FString At = FString::Printf(TEXT("seed %d"), Seed);
    // With no event at this seed in the render, events, identity, timing and gain are not measured (a longer render
    // measures them), nor contradicted; the residual and the silence still hold the render to the silent prediction.
    const auto Add = [&C](const TCHAR* Name, bool bRead, bool bPass, const FString& Detail)
    {
        if (bRead)
        {
            C.Add(Name, bPass, Detail);
            return;
        }
        C.AddUnmeasured(Name, Detail);
    };
    // A coin fed by another node (read back as -1) gives no replay to hold the render to: nothing in it is measured but
    // its headroom.
    const bool bDrawn = Written.Probability >= 0.0, bMeasured = Out.Events > 0;
    const FString None = bDrawn ? FString::Printf(TEXT("%s: inconclusive, the replay places no event in %.1f s to measure (give a longer auditSeconds)"), *At, Frames / SR)
                                : FString::Printf(TEXT("%s: inconclusive, the coin's probability is not set on the graph (fed by another node), so no replay is drawn"), *At);
    Add(TEXT("events"), bMeasured, true, bMeasured ? FString::Printf(TEXT("%s: the replay places %d events in %.1f s"), *At, Out.Events, Frames / SR) : None);
    // Every event the best fit or tied with it; identity is measured once one of them is told apart from every other.
    const bool bMisheard = Out.Identified < Out.Events, bTold = Out.Ambiguous < Out.Events;
    Add(TEXT("identity"), bMeasured && (bMisheard || bTold), !bMisheard,
        !bMeasured ? None
        : bMisheard ? (Misheard.Num() ? FString::Join(Misheard, TEXT("; ")) : FString::Printf(TEXT("%s: %d of %d events not heard as predicted"), *At, Out.Events - Out.Identified, Out.Events))
        : !bTold    ? FString::Printf(TEXT("%s: inconclusive, each of %d events fits another one-shot as well as the one predicted (the same audio), which no fit tells apart"), *At, Out.Events)
                    : FString::Printf(TEXT("%s: each of %d events is heard as the one-shot predicted (the best fit of all %d)%s"), *At, Out.Events, K,
                                      Out.Ambiguous ? *FString::Printf(TEXT("; %d of them fit another one-shot as well (the same audio)"), Out.Ambiguous) : TEXT("")));
    // One event found off its tick fails the rule; with none, an onset not located leaves it unmeasured.
    const bool bOff = Out.WorstOffsetFrames > 0.0;
    const FString Unlocated = Out.Untimed ? FString::Printf(TEXT("%d of %d events' onsets were not located within %d frames of their ticks (a silent onset, nothing heard there, or past the search's work bound)"),
                                                            Out.Untimed, Out.Events, Reach)
                                          : FString();
    Add(TEXT("timing"), bMeasured && (bOff || Out.Untimed == 0), !bOff,
        !bMeasured ? None
        : bOff     ? FString::Printf(TEXT("%s: an event starts %.0f frames off its tick%s%s"), *At, Out.WorstOffsetFrames, Out.Untimed ? TEXT("; ") : TEXT(""), *Unlocated)
        : !Out.Untimed ? FString::Printf(TEXT("%s: every event starts on its tick"), *At)
                       : FString::Printf(TEXT("%s: inconclusive, %s"), *At, *Unlocated));
    Add(TEXT("gain"), bMeasured, Out.WorstGainError <= 0.01, bMeasured ? FString::Printf(TEXT("%s: each one-shot at unit gain, worst %.4f off"), *At, Out.WorstGainError) : None);
    Add(TEXT("residual"), bDrawn, Out.ResidualShare <= 0.01, bDrawn ? FString::Printf(TEXT("%s: the replay explains all but %.4f%% of the output's energy"), *At, 100.0 * Out.ResidualShare) : None);
    Add(TEXT("silence"), bDrawn, Before <= 1e-5,
        bDrawn ? FString::Printf(TEXT("%s: before the first event (%.3f s) the output peaks at %.1f dBFS"), *At, First / SR, 20.0 * FMath::LogX(10.0, FMath::Max(Before, 1e-12))) : None);
    C.Add(TEXT("headroom"), Out.PeakDb <= -1.0, FString::Printf(TEXT("%s: peak %.1f dBFS"), *At, Out.PeakDb));
    return Out;
}
#endif
} // namespace McpSweeteners
