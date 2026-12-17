// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"

namespace McpMusicCheck
{
namespace
{
// Whether the model moves any stem's gain at the tick's block: a fade that starts there moves the gain in that block, so
// gains equal from the block before to the block after mean the request changed nothing audible.
bool MovesMix(const FPlayback& Play, int32 TickBlock)
{
    const int32 From = FMath::Clamp(TickBlock - 1, 0, Play.Blocks - 1), To = FMath::Clamp(TickBlock + 1, From, Play.Blocks - 1);
    for (int32 I = 0; I < Play.K; ++I)
    {
        for (int32 B = From + 1; B <= To; ++B)
        {
            if (!FMath::IsNearlyEqual(Play.Predicted[I][B], Play.Predicted[I][From], 1e-9))
            {
                return true;
            }
        }
    }
    return false;
}

// The output's residual over [From, To) against the whole predicted mix with the gains moved by each shift of -Reach to
// Reach blocks (index Shift + Reach), and the output's energy there; each stem read once a frame for every shift.
TArray<double> ShiftCosts(const FPlayback& Play, int32 From, int32 To, int32 Reach, double& OutEnergy)
{
    TArray<double> Out;
    Out.Init(0.0, 2 * Reach + 1);
    OutEnergy = 0.0;
    TArray<double, TInlineAllocator<16>> Ls, Rs;
    Ls.SetNumZeroed(Play.K);
    Rs.SetNumZeroed(Play.K);
    for (int32 N = From; N < To; ++N)
    {
        for (int32 I = 0; I < Play.K; ++I)
        {
            const int32 P = Play.Position(I, N - Play.Lag);
            Ls[I] = P == INDEX_NONE ? 0.0 : Play.Score.Stems[I].Left[P];
            Rs[I] = P == INDEX_NONE ? 0.0 : Play.Score.Stems[I].Right[P];
        }
        const double Yl = Play.Left[N], Yr = Play.Right[N];
        OutEnergy += Yl * Yl + Yr * Yr;
        for (int32 Shift = -Reach; Shift <= Reach; ++Shift)
        {
            double L = 0.0, R = 0.0;
            for (int32 I = 0; I < Play.K; ++I)
            {
                const double G = Play.GainAt(I, N - Shift * Play.BlockFrames);
                L += G * Ls[I];
                R += G * Rs[I];
            }
            Out[Shift + Reach] += FMath::Square(Yl - L) + FMath::Square(Yr - R);
        }
    }
    return Out;
}
} // namespace

// Where each change landed: the model's gains moved by whole blocks, the shift that best explains the output from just
// before the tick to the fade's end. Every shift that explains it as well as the best, within the noise the best leaves
// (eight frames of its residual, both channels) or the arithmetic's, is a landing the output cannot tell from it: the change
// lands on its tick when all of those lie within a block of it, off it when none does, and is not read (inconclusive)
// when they straddle (the stems it moves are silent, or nearly, about the tick, so every landing sounds alike).
FLandings Land(const FPlayback& Play, const TArray<FRequest>& Requests, int32 PerWindow)
{
    const McpMusicScore::FScore& Score = Play.Score;
    const int32 BlockFrames = Play.BlockFrames, Frames = Play.Frames;
    const double SR = Play.SR, BlockMs = 1000.0 * BlockFrames / SR;
    const TArray<int32> TickFrames = Ticks(EnginePeriodFrames(Play.Written.PeriodS, SR), BlockFrames, Frames);
    FLandings Out;
    Out.bAll = Requests.Num() > 0 || Score.States.Num() <= 1;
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
        const FString Asked = FString::Printf(TEXT("%s asked at %.3f s"), *StateName(Score, Request.State), Request.Frame / SR);
        if (Tick == INDEX_NONE || Tick >= Frames)
        {
            // A change the render ends before is not heard, so it is not proven to land.
            Out.bAll = false;
            Out.Details.Add(FString::Printf(TEXT("%s lands after the %.1f s render: not heard"), *Asked, Frames / SR));
            continue;
        }
        if (!MovesMix(Play, Tick / BlockFrames))
        {
            // Every landing predicts the same output, so there is no timing to read: say so rather than score a shift.
            Out.Details.Add(FString::Printf(TEXT("%s changes no stem's gain: no audible change to measure"), *Asked));
            continue;
        }
        const int32 TickWindow = Tick / BlockFrames / PerWindow;
        const int32 Span = FMath::CeilToInt(Score.FadeSeconds() * SR / BlockFrames / PerWindow) + 3;
        constexpr int32 Reach = 24;
        const int32 RegionFrom = FMath::Max(0, (TickWindow - 3) * PerWindow * BlockFrames);
        const int32 RegionTo = FMath::Min(Frames, (TickWindow + Span) * PerWindow * BlockFrames);
        double Energy = 0.0;
        const TArray<double> Costs = ShiftCosts(Play, RegionFrom, RegionTo, Reach, Energy);
        int32 Best = 0;
        for (int32 At = 1; At < Costs.Num(); ++At)
        {
            Best = Costs[At] < Costs[Best] ? At : Best;
        }
        const double Floor = 8.0 * Costs[Best] / FMath::Max(1, RegionTo - RegionFrom) + 1e-12 * Energy;
        bool bNear = false, bFar = false;
        int32 Lo = Reach, Hi = -Reach;
        for (int32 At = 0; At < Costs.Num(); ++At)
        {
            if (Costs[At] <= Costs[Best] + Floor)
            {
                (FMath::Abs(At - Reach) <= 1 ? bNear : bFar) = true;
                Lo = FMath::Min(Lo, At - Reach);
                Hi = FMath::Max(Hi, At - Reach);
            }
        }
        if (bNear && bFar)
        {
            ++Out.Unread;
            Out.Details.Add(FString::Printf(TEXT("%s: landings from %+.0f to %+.0f ms of the tick %.3f s explain the output alike (the stems it moves are silent, or nearly, there), ")
                                            TEXT("so its landing is not read"), *Asked, Lo * BlockMs, Hi * BlockMs, Tick / SR));
            continue;
        }
        const double Ms = (Best - Reach) * BlockMs;
        Out.WorstMs = FMath::Max(Out.WorstMs, FMath::Abs(Ms));
        Out.bAll = Out.bAll && bNear;
        Out.Details.Add(FString::Printf(TEXT("%s landed at the tick %.3f s (%+.0f ms)"), *Asked, Tick / SR, Ms));
    }
    return Out;
}
} // namespace McpMusicCheck
