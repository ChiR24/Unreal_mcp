// Copyright (c) 2025 EngineWire Contributors
//
// compile_camera_path's route (McpCameraPath.h): dynamic programming over a grid of toric coordinates in time. The grid
// is the share of beta's range (0.12 to 0.88 of (0, pi - alpha), so the camera never stands on top of a subject) by the
// elevation of the triangle's plane (-25 to 80 degrees) on one side of the line, a layer per sample time; a step joins a
// cell to the cells of the next layer within the turn limit. Each cell is judged by the world at that time (a camera
// that clips, loses a subject or rolls past the limit stands nowhere), costs its distance from the preferred view, and
// each step costs its turn squared, so the cheapest route is the calmest one that stays safe. Exact over the grid.
#include "Domains/Sequence/CameraPath/McpCameraPath.h"

namespace McpCameraPath
{
namespace
{
constexpr double ShareLow = 0.12, ShareHigh = 0.88;
constexpr double ElevationLow = -25.0, ElevationHigh = 80.0; // degrees
constexpr double PreferWeight = 4.0, TurnWeight = 1.0, OccludedWeight = 6.0, MarginWeight = 0.5;

struct FCell
{
    double Cost = TNumericLimits<double>::Max();
    int32 From = INDEX_NONE;
    bool bSafe = false;
    double Own = 0.0;
};

FPath PlanSide(const FWorld& World, const FProblem& Problem, int32 Side)
{
    FPath Path;
    Path.Side = Side;
    const double AlphaAngle = McpToric::Alpha(Problem.ScreenA, Problem.ScreenB, Problem.Lens);
    const double BetaRange = PI - AlphaAngle;
    const TArray<double> Times = SampleTimes(Problem);
    const int32 Layers = Times.Num();
    const int32 NB = FMath::Max(3, Problem.BetaCells), NE = FMath::Max(3, Problem.PhiCells);
    const auto Share = [&](int32 I) { return ShareLow + (ShareHigh - ShareLow) * I / (NB - 1); };
    const auto Elevation = [&](int32 J) { return FMath::DegreesToRadians(ElevationLow + (ElevationHigh - ElevationLow) * J / (NE - 1)); };
    const auto Coords = [&](int32 I, int32 J) {
        McpToric::FCoords C;
        C.Beta = Share(I) * BetaRange;
        C.Phi = Side > 0 ? Elevation(J) : PI - Elevation(J); // the left side is the right one mirrored through the up plane
        return C;
    };
    const double StepSeconds = Problem.Seconds / (Layers - 1);
    const double MaxTurn = Problem.MaxTurnPerSecond * StepSeconds;
    // The cells a step may cross without turning faster than the limit: none when one cell is more than a step's turn,
    // so a camera too slow for the grid holds its place on the torus rather than turning faster than it may.
    const int32 ReachB = FMath::Max(0, FMath::FloorToInt(MaxTurn / (BetaRange * (ShareHigh - ShareLow) / (NB - 1)) + 1e-9));
    const int32 ReachE = FMath::Max(0, FMath::FloorToInt(MaxTurn / FMath::DegreesToRadians((ElevationHigh - ElevationLow) / (NE - 1)) + 1e-9));
    TArray<TArray<FCell>> Grid;
    Grid.SetNum(Layers);
    TArray<FVector> As, Bs;
    As.SetNum(Layers);
    Bs.SetNum(Layers);
    const auto Place = [&](int32 K, int32 I, int32 J, FVector& OutLocation, FQuat& OutRotation) {
        OutLocation = McpToric::Position(As[K], Bs[K], AlphaAngle, Coords(I, J));
        OutRotation = McpToric::Orientation(OutLocation, As[K], Bs[K], Problem.ScreenA, Problem.ScreenB, Problem.Lens);
    };
    for (int32 K = 0; K < Layers; ++K)
    {
        const double T = Times[K];
        World.Subjects(T, As[K], Bs[K]);
        Grid[K].SetNum(NB * NE);
        bool bAny = false;
        for (int32 I = 0; I < NB; ++I)
        {
            for (int32 J = 0; J < NE; ++J)
            {
                FVector Location;
                FQuat Rotation;
                Place(K, I, J, Location, Rotation);
                FCell& Cell = Grid[K][I * NE + J];
                ++Path.States;
                const double Roll = FMath::Abs(Rotation.Rotator().Roll);
                FVerdict Verdict = Roll > Problem.MaxRollDegrees ? FVerdict() : World.Judge(Location, Rotation, T);
                if (Roll > Problem.MaxRollDegrees)
                {
                    Verdict.bSafe = false;
                }
                Cell.bSafe = Verdict.bSafe;
                if (!Verdict.bSafe)
                {
                    ++Path.Blocked;
                    continue;
                }
                bAny = true;
                const double DShare = Share(I) - Problem.PreferredBeta;
                const double DElev = Elevation(J) - Problem.PreferredPhi;
                const double Margin = FMath::Clamp(Verdict.Clearance, 0.0, 1000.0) / 1000.0;
                Cell.Own = PreferWeight * (DShare * DShare + DElev * DElev) + OccludedWeight * Verdict.Occluded + MarginWeight * (1.0 - Margin);
            }
        }
        if (!bAny)
        {
            Path.Error = FString::Printf(TEXT("no safe place for the camera at %.2f s on this side of the line"), T);
            Path.BlockedAt = T;
            return Path;
        }
    }
    for (int32 C = 0; C < NB * NE; ++C)
    {
        if (Grid[0][C].bSafe)
        {
            Grid[0][C].Cost = Grid[0][C].Own;
        }
    }
    for (int32 K = 1; K < Layers; ++K)
    {
        bool bReached = false;
        for (int32 I = 0; I < NB; ++I)
        {
            for (int32 J = 0; J < NE; ++J)
            {
                FCell& Cell = Grid[K][I * NE + J];
                if (!Cell.bSafe)
                {
                    continue;
                }
                for (int32 PI_ = FMath::Max(0, I - ReachB); PI_ <= FMath::Min(NB - 1, I + ReachB); ++PI_)
                {
                    for (int32 PJ = FMath::Max(0, J - ReachE); PJ <= FMath::Min(NE - 1, J + ReachE); ++PJ)
                    {
                        const FCell& Prev = Grid[K - 1][PI_ * NE + PJ];
                        if (Prev.Cost == TNumericLimits<double>::Max())
                        {
                            continue;
                        }
                        const double DB = (Share(I) - Share(PI_)) * BetaRange, DE = Elevation(J) - Elevation(PJ);
                        if (FMath::Abs(DB) > MaxTurn + 1e-9 || FMath::Abs(DE) > MaxTurn + 1e-9)
                        {
                            continue;
                        }
                        const double Cost = Prev.Cost + Cell.Own + TurnWeight * (DB * DB + DE * DE) / (StepSeconds * StepSeconds);
                        if (Cost < Cell.Cost)
                        {
                            Cell.Cost = Cost;
                            Cell.From = PI_ * NE + PJ;
                        }
                    }
                }
                bReached |= Cell.Cost < TNumericLimits<double>::Max();
            }
        }
        if (!bReached)
        {
            Path.Error = FString::Printf(TEXT("the safe places at %.2f s are too far from those before to reach within the turn limit"), Times[K]);
            Path.BlockedAt = Times[K];
            return Path;
        }
    }
    int32 Best = INDEX_NONE;
    for (int32 C = 0; C < NB * NE; ++C)
    {
        Best = Grid[Layers - 1][C].Cost < (Best == INDEX_NONE ? TNumericLimits<double>::Max() : Grid[Layers - 1][Best].Cost) ? C : Best;
    }
    Path.Cost = Grid[Layers - 1][Best].Cost;
    Path.Samples.SetNum(Layers);
    for (int32 K = Layers - 1, C = Best; K >= 0; C = Grid[K][C].From, --K)
    {
        FPathSample& Sample = Path.Samples[K];
        Sample.Seconds = Times[K];
        Sample.Coords = Coords(C / NE, C % NE);
        Place(K, C / NE, C % NE, Sample.Location, Sample.Rotation);
        Sample.Verdict = World.Judge(Sample.Location, Sample.Rotation, Sample.Seconds);
    }
    return Path;
}
} // namespace

TArray<double> SampleTimes(const FProblem& Problem)
{
    const int32 Layers = FMath::Max(2, FMath::CeilToInt(Problem.Seconds / Problem.Step) + 1);
    TArray<double> Times;
    for (int32 K = 0; K < Layers; ++K)
    {
        Times.Add(Problem.Seconds * K / (Layers - 1));
    }
    return Times;
}

int64 GridStates(const FProblem& Problem)
{
    return FMath::Max<int64>(2, FMath::CeilToInt64(Problem.Seconds / Problem.Step) + 1) * FMath::Max(3, Problem.BetaCells) * FMath::Max(3, Problem.PhiCells);
}

FPath Plan(const FWorld& World, const FProblem& Problem)
{
    // From the right of the line from A to B, A stands left of B in the frame; from the left, right of it: the other side
    // holds the screens only with the camera upside down.
    return PlanSide(World, Problem, Problem.Side != 0 ? Problem.Side : Problem.ScreenA.X < Problem.ScreenB.X ? 1 : -1);
}
} // namespace McpCameraPath
