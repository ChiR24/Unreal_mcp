// Copyright (c) 2025 EngineWire Contributors
//
// The landmarks' solve (McpBiomeLandmarks.h). Each landmark's candidates are ground samples (every k-th, at most
// MaxCandidates) where it fits on its own and a walk from the roads reaches it. CP-SAT takes one Boolean per candidate,
// exactly one true for each landmark, and for each pair the spots that hold together: a spot implies one of the other's
// compatible spots, or rules out its incompatible ones, whichever list is shorter. Every pair's constraints are enforced
// by an assumption, so a layout that cannot exist answers with the pairs that rule it out. The objective is the steepest
// ground under each footprint (tenths of a degree) and the metres to what each must be near. The walk is checked on the
// layout (other landmarks may wall one off); each landmark walled off is cut (it, or a landmark on the rim of the ground
// it stands in, moves) and the model solved again; then on a Recast nav mesh of the ground (McpBiomeLandmarkNav.cpp), cut
// and solved again the same way. Simulated annealing then moves the landmarks off the grid (McpBiomeLandmarkAnneal.cpp).

#include "Biome/McpBiomeLandmarks.h"

#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "HAL/PlatformTime.h"

namespace McpBiome
{
namespace
{
struct FSpot
{
    FVector2D At;
    double Z = 0.0;
    int64 Cost = 0;
};

} // namespace

int32 CandidateStride(const FLandmarkPlan& Plan)
{
    int32 ValidCount = 0;
    for (const uint8 V : Plan.Ground.Valid)
    {
        ValidCount += V;
    }
    return FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(double(ValidCount) / FMath::Max(Plan.MaxCandidates, 1))));
}

bool AllReached(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, TArray<TArray<int32>>* OutPaths)
{
    TArray<bool> Reached;
    TArray<TArray<int32>> Paths = Walk(Plan, At, TArray<uint8>(), Reached);
    if (OutPaths)
    {
        *OutPaths = MoveTemp(Paths);
    }
    return !Reached.Contains(false);
}

namespace
{
// The candidates of each landmark, and for one with none, the rule that ruled out most of the ground.
bool Candidates(const FLandmarkPlan& Plan, TArray<TArray<FSpot>>& Out, TArray<TArray<FIntPoint>>& OutFitting, FString& OutWhy)
{
    const FGround& Ground = Plan.Ground;
    const int32 Stride = CandidateStride(Plan);
    // The ground a walk reaches with no landmark in the way: a spot beside none of it is reached by no layout.
    const TArray<uint8> Walked = Walkable(Plan);
    for (int32 L = 0; L < Plan.Landmarks.Num(); ++L)
    {
        TMap<FString, int32> Ruled;
        TArray<FSpot>& Spots = Out.AddDefaulted_GetRef();
        TArray<FIntPoint>& Fit = OutFitting.AddDefaulted_GetRef();
        TArray<FIntPoint> Tried = Plan.Samples.IsValidIndex(L) ? Plan.Samples[L] : TArray<FIntPoint>();
        const bool bWhole = Tried.Num() == 0;
        for (int32 Y = 0; bWhole && Y < Ground.Height; Y += Stride)
        {
            for (int32 X = 0; X < Ground.Width; X += Stride) Tried.Add({X, Y});
        }
        for (const FIntPoint& Sample : Tried)
        {
            const int32 X = Sample.X, Y = Sample.Y;
            const FVector2D At = Ground.Origin + FVector2D(X, Y) * Ground.Cell;
            double Z = 0.0, Slope = 0.0;
            const TCHAR* Why = nullptr;
            if (!LandmarkFits(Plan, L, At, Z, Slope, &Why))
            {
                Ruled.FindOrAdd(Why)++;
                continue;
            }
            if (Plan.Landmarks[L].bReachable && !Beside(Plan, L, At, Walked))
            {
                Ruled.FindOrAdd(TEXT("reachable"))++;
                continue;
            }
            Spots.Add({At, Z, LandmarkCost(Plan, L, At, Slope)});
            Fit.Add(Sample);
        }
        if (Spots.Num() == 0)
        {
            Ruled.ValueSort([](int32 A, int32 B) { return A > B; });
            TArray<FString> Counts;
            for (const TPair<FString, int32>& Rule : Ruled)
            {
                Counts.Add(FString::Printf(TEXT("%s %d"), *Rule.Key, Rule.Value));
            }
            OutWhy = FString::Printf(TEXT("'%s' fits nowhere on its own: the spots tried fail its rules (%s)"), *Plan.Landmarks[L].Name, *FString::Join(Counts, TEXT(", ")));
            return false;
        }
    }
    return true;
}
} // namespace

FLandmarkSolve PlaceOnGrid(const FLandmarkPlan& Plan)
{
    FLandmarkSolve Out;
    const double Start = FPlatformTime::Seconds();
    Out.Solver = TEXT("cp-sat");
    TArray<TArray<FSpot>> Spots;
    if (Plan.Landmarks.Num() == 0)
    {
        Out.bPlaced = Out.bOptimal = true;
        return Out;
    }
    if (!McpCpSat::Available(Out.Why))
    {
        Out.bNoSolver = true;
        return Out;
    }
    if (!Candidates(Plan, Spots, Out.Fitting, Out.Why))
    {
        return Out;
    }
    for (const TArray<FSpot>& Each : Spots)
    {
        Out.Candidates.Add(Each.Num());
    }
    McpCpSat::FModel M;
    TArray<TArray<int32>> X;
    McpCpSat::FExpr Objective;
    for (int32 L = 0; L < Spots.Num(); ++L)
    {
        TArray<int32>& Vars = X.AddDefaulted_GetRef();
        for (const FSpot& Spot : Spots[L])
        {
            Vars.Add(M.NewBool());
            Objective.Add(Vars.Last(), Spot.Cost);
        }
        M.ExactlyOne(Vars);
    }
    TArray<int32> PairLiteral;
    TArray<FIntPoint> Pairs;
    for (int32 A = 0; A < Spots.Num(); ++A)
    {
        for (int32 B = A + 1; B < Spots.Num(); ++B)
        {
            const int32 P = M.NewBool();
            Pairs.Add(FIntPoint(A, B));
            PairLiteral.Add(P);
            for (int32 I = 0; I < Spots[A].Num(); ++I)
            {
                TArray<int32> With, Without;
                for (int32 J = 0; J < Spots[B].Num(); ++J)
                {
                    (PairHolds(Plan, A, Spots[A][I].At, B, Spots[B][J].At) ? With : Without).Add(X[B][J]);
                }
                if (Without.Num() == 0)
                {
                    continue;
                }
                if (With.Num() <= Without.Num())
                {
                    With.Append({McpCpSat::Not(X[A][I]), McpCpSat::Not(P)});
                    M.BoolOr(With);
                }
                else
                {
                    McpCpSat::FExpr None;
                    for (const int32 V : Without)
                    {
                        None.Add(V, 1);
                    }
                    M.Linear(None, 0, 0, {X[A][I], P});
                }
            }
        }
    }
    M.SetAssumptions(PairLiteral);
    M.Minimize(Objective);
    McpCpSat::FParams Params;
    Params.Seconds = FMath::Clamp(Plan.Seconds, 0.1, 120.0);
    Params.Workers = 1;  // the same call lays the same landmarks
    Params.Seed = Plan.Seed;
    TArray<FVector2D> At;
    TArray<int32> Chosen;
    // The budget is for every round's solve together.
    const double Ends = Start + Params.Seconds;
    for (int32 NavRound = 0;; ++NavRound)
    {
        for (int32 Round = 0; Round < 200; ++Round)
        {
            Params.Seconds = Ends - FPlatformTime::Seconds();
            if (Params.Seconds < 0.05)
            {
                Out.bTimedOut = true;
                Out.Why = FString::Printf(TEXT("no layout walked within %.1f s (%d walk cuts, %d nav cuts)"), Plan.Seconds, Out.WalkCuts, Out.NavCuts);
                return Out;
            }
            const McpCpSat::FResult R = McpCpSat::Solve(M, Params);
            if (R.Status == McpCpSat::EStatus::Infeasible)
            {
                TArray<FString> Named;
                for (const int32 Lit : R.Core)
                {
                    const int32 K = PairLiteral.IndexOfByKey(Lit);
                    if (K != INDEX_NONE) Named.Add(FString::Printf(TEXT("'%s' with '%s'"), *Plan.Landmarks[Pairs[K].X].Name, *Plan.Landmarks[Pairs[K].Y].Name));
                }
                Out.Why = Out.NavCuts > 0 ? FString::Printf(TEXT("every layout the pairs allow leaves a landmark off the nav mesh walked from the roads (%d walk cuts, %d nav cuts)"), Out.WalkCuts, Out.NavCuts)
                        : Out.WalkCuts > 0 ? FString::Printf(TEXT("every layout the pairs allow walls a landmark off from the roads (%d walk cuts)"), Out.WalkCuts)
                        : Named.Num() > 0 ? TEXT("no layout holds these pairs together: ") + FString::Join(Named, TEXT(", ")) : FString(TEXT("no layout holds"));
                return Out;
            }
            if (!R.HasSolution())
            {
                Out.bTimedOut = true;
                Out.Why = FString::Printf(TEXT("CP-SAT found no layout within %.1f s (%s, %d walk cuts, %d nav cuts)"), Plan.Seconds, McpCpSat::StatusName(R.Status), Out.WalkCuts, Out.NavCuts);
                return Out;
            }
            At.Reset();
            Chosen.Reset();
            for (int32 L = 0; L < Spots.Num(); ++L)
            {
                for (int32 I = 0; I < Spots[L].Num(); ++I)
                {
                    if (R.True(X[L][I]))
                    {
                        At.Add(Spots[L][I].At);
                        Chosen.Add(X[L][I]);
                    }
                }
            }
            Out.bOptimal = R.Status == McpCpSat::EStatus::Optimal;
            Out.SolverCost = R.Objective;
            TArray<bool> Reached;
            Walk(Plan, At, TArray<uint8>(), Reached);
            if (!Reached.Contains(false))
            {
                break;
            }
            // A logic-based Benders cut for each landmark walled off: it, or one of the landmarks along the rim of the ground
            // it stands in, must move (ground no layout opens is ruled out for it alone).
            Cut(Plan, M, At, Chosen, Reached, Out.WalkCuts);
            At.Reset();
        }
        if (At.Num() != Spots.Num())
        {
            Out.Why = FString::Printf(TEXT("the walk still walled a landmark off after %d walk cuts"), Out.WalkCuts);
            return Out;
        }
        AnnealLandmarks(Plan, At, Out);
        AllReached(Plan, At, &Out.Paths);
        Out.Poses.Reset();
        for (int32 L = 0; L < At.Num(); ++L)
        {
            double Z = 0.0, Slope = 0.0;
            LandmarkFits(Plan, L, At[L], Z, Slope);
            Out.Poses.Add({FVector(At[L], Z), FacingYaw(Plan, L, At)});
        }
        // The engine in the loop (McpBiomeLandmarkNav.cpp): walked on a Recast nav mesh of the ground as read; a
        // landmark it does not reach is cut as the grid walk cuts, and the layout solved again.
        const ENavStep Step = NavStep(Plan, M, Chosen, NavRound, Ends, Out);
        if (Step == ENavStep::Fail) return Out;
        if (Step == ENavStep::Done) break;
        At.Reset();
    }
    Out.bPlaced = true;
    Out.Seconds = FPlatformTime::Seconds() - Start;
    return Out;
}
} // namespace McpBiome
