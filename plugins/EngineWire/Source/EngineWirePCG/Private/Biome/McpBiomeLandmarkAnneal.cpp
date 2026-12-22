// Copyright (c) 2025 EngineWire Contributors
//
// The landmarks' annealing (McpBiomeLandmarks.h): from the solver's grid spots, a step moves one landmark up to half the
// candidates' spacing (shrinking as it cools, geometric from 10 to a hundredth of it, in the objective's own units); a
// step that breaks any rule of its own, any pair's, or the walk is never taken; one that costs more stands by the
// Metropolis rule; the cheapest layout seen is kept, so the cost never rises above the solver's. Before it, the grid the
// solver picks from is refined coarse to fine while no layout holds on it.

#include "Biome/McpBiomeLandmarks.h"

#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

namespace McpBiome
{
namespace
{
// The samples of the next grid, Fine apart, per landmark: round each spot it fit at on the grid Coarse apart (the square
// half that spacing each way), or none (the whole ground at Fine) for one that fit nowhere.
TArray<TArray<FIntPoint>> Refined(const FGround& Ground, const TArray<TArray<FIntPoint>>& Fitting, int32 Landmarks, int32 Coarse, int32 Fine)
{
    TArray<TArray<FIntPoint>> Out;
    for (int32 L = 0; L < Landmarks; ++L)
    {
        TSet<FIntPoint> Near;
        const int32 Half = Coarse / 2;
        for (const FIntPoint& Spot : Fitting.IsValidIndex(L) ? Fitting[L] : TArray<FIntPoint>())
        {
            for (int32 DY = -Half / Fine * Fine; DY <= Half; DY += Fine)
            {
                for (int32 DX = -Half / Fine * Fine; DX <= Half; DX += Fine)
                {
                    const FIntPoint At = Spot + FIntPoint(DX, DY);
                    if (At.X >= 0 && At.Y >= 0 && At.X < Ground.Width && At.Y < Ground.Height) Near.Add(At);
                }
            }
        }
        Out.Add(Near.Array());
        Out.Last().Sort([](const FIntPoint& A, const FIntPoint& B) { return A.Y != B.Y ? A.Y < B.Y : A.X < B.X; });
    }
    return Out;
}

double TotalCost(const FLandmarkPlan& Plan, const TArray<FVector2D>& At)
{
    double Sum = 0.0;
    for (int32 L = 0; L < At.Num(); ++L)
    {
        double Z = 0.0, Slope = 0.0;
        LandmarkFits(Plan, L, At[L], Z, Slope);
        Sum += double(LandmarkCost(Plan, L, At[L], Slope));
    }
    return Sum;
}
} // namespace

int64 LandmarkCost(const FLandmarkPlan& Plan, int32 L, const FVector2D& At, double Slope)
{
    double Metres = 0.0;
    for (const FRelation& Rel : Plan.Landmarks[L].Relations)
    {
        Metres += Rel.To.Kind != FTarget::EKind::Landmark && Rel.MaxCm < TNumericLimits<double>::Max() ? DistanceTo(Plan, Rel.To, At, TArray<FVector2D>()) / 100.0 : 0.0;
    }
    return FMath::RoundToInt64(Slope * 10.0 + Metres);
}

void AnnealLandmarks(const FLandmarkPlan& Plan, TArray<FVector2D>& At, FLandmarkSolve& Out)
{
    FRandomStream Random(Plan.Seed);
    const double Reach = 0.5 * Plan.Ground.Cell * CandidateStride(Plan);
    TArray<FVector2D> Now = At;
    double Current = TotalCost(Plan, Now), Best = Current;
    for (int32 K = 0; K < Plan.AnnealSteps; ++K)
    {
        const double Fall = double(K) / FMath::Max(Plan.AnnealSteps, 1), T = 10.0 * FMath::Pow(0.01, Fall), Shrink = FMath::Max(1.0 - Fall, 0.1);
        const int32 L = Random.RandHelper(Now.Num());
        const FVector2D Try = Now[L] + FVector2D(Random.FRandRange(-Reach, Reach), Random.FRandRange(-Reach, Reach)) * Shrink;
        double Z = 0.0, Slope = 0.0;
        bool bHolds = LandmarkFits(Plan, L, Try, Z, Slope);
        for (int32 Other = 0; bHolds && Other < Now.Num(); ++Other)
        {
            bHolds = Other == L || PairHolds(Plan, FMath::Min(L, Other), L < Other ? Try : Now[Other], FMath::Max(L, Other), L < Other ? Now[Other] : Try);
        }
        if (!bHolds)
        {
            continue;
        }
        TArray<FVector2D> Next = Now;
        Next[L] = Try;
        const double Cost = TotalCost(Plan, Next);
        if ((Cost <= Current || Random.FRand() < FMath::Exp((Current - Cost) / T)) && AllReached(Plan, Next))
        {
            Now = MoveTemp(Next);
            Current = Cost;
            ++Out.Accepted;
            if (Current < Best)
            {
                Best = Current;
                At = Now;
            }
        }
    }
    Out.Cost = Best;
}
FLandmarkSolve PlaceLandmarks(const FLandmarkPlan& Plan)
{
    const double Start = FPlatformTime::Seconds();
    FLandmarkPlan Grid = Plan;
    FLandmarkSolve Out;
    // Each finer grid is first tried round where the landmarks fit (Refined), then, if no layout holds there, over the
    // whole ground at that spacing, so a layout no coarse spot was near is still found and "no layout" still covers
    // every sample of the finest grid tried.
    bool bLocal = false;
    FString Proved; // why the last grid solved to its end has no layout
    for (int32 Refine = 0;; ++Refine)
    {
        Grid.Seconds = FMath::Max(0.1, Plan.Seconds - (FPlatformTime::Seconds() - Start));
        Out = PlaceOnGrid(Grid);
        Out.Stride = CandidateStride(Grid);
        Out.Refinements = Refine;
        Out.bLocalGrid = bLocal;
        if (!Out.bTimedOut) Proved = Out.Why;
        // A layout found, no solver, a solver out of time, or every sample already a candidate: nothing finer to try.
        const bool bFiner = !Out.bPlaced && !Out.bNoSolver && !Out.bTimedOut && (bLocal || Out.Stride > 1) &&
                            Plan.Seconds - (FPlatformTime::Seconds() - Start) > 0.25 * Plan.Seconds;
        if (!bFiner) break;
        if (bLocal)
        {
            Grid.Samples.Reset(); // the whole ground at the spacing just tried round the fits
            bLocal = false;
            continue;
        }
        Grid.MaxCandidates *= 4; // half the spacing each way
        Grid.Samples = Refined(Grid.Ground, Out.Fitting, Grid.Landmarks.Num(), Out.Stride, CandidateStride(Grid));
        bLocal = true;
    }
    // The budget cut the last grid short: the one before it named the rule or the pairs, which this one alone does not.
    if (Out.bTimedOut && !Proved.IsEmpty())
    {
        Out.Why = FString::Printf(TEXT("%s on a coarser grid, and on a finer one %s"), *Proved, *Out.Why);
    }
    if (!Out.bPlaced && Out.Refinements > 0 && !Out.Why.IsEmpty())
    {
        Out.Why += FString::Printf(TEXT(" (on candidates every %d sample(s), after %d finer grid(s))"), Out.Stride, Out.Refinements);
    }
    Out.Seconds = FPlatformTime::Seconds() - Start;
    return Out;
}
} // namespace McpBiome
