// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Biome/McpBiome.h"

// A biome's landmarks laid by the plan's E1 constraint layout engine: the call states relations (near a road, a point or
// another landmark; at least so far from one; facing one; seen from a point; reachable on foot) and the layout is solved,
// never guessed. Discrete first: every landmark's candidate spots on the ground grid, each already holding the rules of
// that landmark alone, and CP-SAT picks one spot each so every pair's rules hold and the footprints are flattest. The walk
// is checked in the loop: a layout that walls a landmark off from the roads is cut away and solved again. Then annealing
// moves each off the grid for flatter ground, every rule checked at each step. The plants grow after, around the
// landmarks and off the walk to each (McpBiomeCompile.cpp), so the biome as a whole keeps what the layout proved.
class FJsonObject;
class UWorld;
namespace McpCpSat
{
class FModel;
}

namespace McpBiome
{
struct FTarget
{
    enum class EKind : uint8
    {
        Road,       // the nearest of the roads
        Landmark,   // another landmark, by index
        Point,
    };
    EKind Kind = EKind::Road;
    int32 Index = INDEX_NONE;
    FVector Point = FVector::ZeroVector;
};

struct FRelation
{
    FTarget To;
    double MinCm = 0.0;                              // far: at least this far
    double MaxCm = TNumericLimits<double>::Max();    // near: at most this far
};

struct FLandmark
{
    FString Name;
    FString MeshPath;
    double RadiusCm = 300.0;      // its footprint: the ground under it held to SlopeMaxDeg, nothing else on it
    double TopCm = 300.0;         // its mesh's top over its pivot, which a view from SeenFrom must reach
    double SlopeMaxDeg = 8.0;
    FVector2D HeightCm = FVector2D(-1e9, 1e9);
    TArray<FRelation> Relations;
    bool bFaces = false;
    FTarget Faces;
    TArray<FVector> SeenFrom;     // eyes with an open line over the ground to its top
    bool bReachable = true;       // walked to from a road (or WalkFrom) over ground no steeper than WalkSlopeDeg
};

struct FLandmarkPose
{
    FVector Location = FVector::ZeroVector;
    double Yaw = 0.0;
};

struct FLandmarkPlan
{
    FGround Ground;
    TArray<FRoad> Roads;
    TArray<FSightline> Sightlines;
    TArray<FLandmark> Landmarks;
    TArray<FVector> WalkFrom;     // where walks start; the roads when empty
    double WalkSlopeDeg = 30.0;
    double GapCm = 200.0;         // between two landmarks' footprints, room to walk
    double Seconds = 5.0;
    int32 Seed = 0;
    int32 AnnealSteps = 400;
    int32 MaxCandidates = 400;    // spots tried for each landmark
    /** Per landmark, the ground samples tried (x, y); empty for one: every CandidateStride-th sample of the ground. */
    TArray<TArray<FIntPoint>> Samples;
    /** The engine's walk on a laid layout: which landmarks a nav mesh walked from the roads reaches; false when it cannot
        be asked (why). Unset: the grid walk alone. */
    TFunction<bool(const TArray<FLandmarkPose>&, TArray<bool>&, FString&)> NavReach;
    int32 NavRounds = 4;          // layouts laid and walked before giving up
};

struct FLandmarkSolve
{
    bool bPlaced = false;
    bool bOptimal = false;
    bool bNoSolver = false;              // the CP-SAT library is not here
    FString Solver;
    FString Why;                         // why there is no layout: the rule or the pairs that leave none
    TArray<FLandmarkPose> Poses;
    TArray<int32> Candidates;            // spots each landmark could take on its own
    TArray<TArray<FIntPoint>> Fitting;   // per landmark, the samples it fit at (its candidates)
    TArray<TArray<int32>> Paths;         // ground samples of the walk to each landmark, kept bare of plants
    int32 WalkCuts = 0;
    bool bTimedOut = false;              // the solver ran out of time (a finer grid would not help)
    int32 Stride = 1;                    // the candidates' spacing in ground samples, of the last grid solved
    int32 Refinements = 0;               // grids refined (each half the spacing) before this one
    bool bLocalGrid = false;             // the last grid was only round the spots each landmark fit at
    int32 NavRounds = 0;                 // layouts walked on the nav mesh
    int32 NavCuts = 0;
    bool bNavReached = false;            // the last layout walked reached every landmark that must be reached
    TArray<FString> NavUnreached;        // those it did not, by name
    FString NavWhy;                      // why the nav mesh could not be asked
    int32 Accepted = 0;
    double SolverCost = 0.0;
    double Cost = 0.0;
    double Seconds = 0.0;
};

/** The layout, coarse to fine (McpBiomeLandmarkAnneal.cpp): solved on candidates every CandidateStride samples; when no
    layout holds on that grid (no spot, the pairs, the walk or the nav mesh rule every one out), on a grid of half the
    spacing, down to every sample while the budget lasts, so "no layout" is said only of the finest grid tried. The
    finer grid is adaptive: a landmark that fit somewhere is tried at half the spacing only round the spots it fit at
    (where a pair or the walk ruled it out, a step aside may hold), one that fit nowhere over the whole ground. */
FLandmarkSolve PlaceLandmarks(const FLandmarkPlan& Plan);
/** One grid's solve (McpBiomeLandmarkSolve.cpp). */
FLandmarkSolve PlaceOnGrid(const FLandmarkPlan& Plan);

/** A logic-based Benders cut for each landmark not Reached at its grid spot At (Chosen its literal): it, or one of the
    landmarks on the rim of the ground it stands in, moves (McpBiomeLandmarkNav.cpp). */
void Cut(const FLandmarkPlan& Plan, McpCpSat::FModel& M, const TArray<FVector2D>& At, const TArray<int32>& Chosen, const TArray<bool>& Reached, int32& Count);
enum class ENavStep : uint8
{
    Next,  // cut, solve again
    Done,  // walked (or no nav mesh asked)
    Fail,  // Out.Why says why
};
/** One nav round on Out.Poses (annealed from the grid spots Chosen picked): walked, and on a miss that whole choice cut
    and sent round again. */
ENavStep NavStep(const FLandmarkPlan& Plan, McpCpSat::FModel& M, const TArray<int32>& Chosen, int32 Round, double Ends, FLandmarkSolve& Out);
/** The walk on a Recast nav mesh built in a probe world for the level's agent (no steeper than WalkSlopeDeg) on the
    ground as read, each landmark's mesh standing at its pose: a landmark is reached when nav polygons a start reaches
    lie beside its footprint. Facts about the build go into Report. */
bool NavReachOnGround(UWorld* World, const FLandmarkPlan& Plan, const TArray<FLandmarkPose>& Poses, TArray<bool>& OutReached, FString& OutWhy, const TSharedPtr<FJsonObject>& Report);
/** The solver's layout At moved off the grid by simulated annealing (McpBiomeLandmarkAnneal.cpp); Out.Accepted, Out.Cost. */
void AnnealLandmarks(const FLandmarkPlan& Plan, TArray<FVector2D>& At, FLandmarkSolve& Out);
/** A landmark's share of the objective at At: tenths of a degree of its steepest ground, metres to what it must be near. */
int64 LandmarkCost(const FLandmarkPlan& Plan, int32 L, const FVector2D& At, double Slope);
/** Every how many ground samples a landmark's candidate spots stand, so each has about MaxCandidates. */
int32 CandidateStride(const FLandmarkPlan& Plan);
/** Whether the walk reaches every landmark that must be reached, with all of them at At; the paths to each. */
bool AllReached(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, TArray<TArray<int32>>* OutPaths = nullptr);

/** Whether landmark L may stand at At on its own: footprint on ground within its slope and height, clear of the roads and
    the sightlines, seen from each of SeenFrom, its road and point relations held. OutZ is the ground there, OutSlope the
    steepest sample under its footprint; OutWhy names the first rule that fails. */
bool LandmarkFits(const FLandmarkPlan& Plan, int32 L, const FVector2D& At, double& OutZ, double& OutSlope, const TCHAR** OutWhy = nullptr);
/** Whether landmarks A at AtA and B at AtB may stand together: footprints GapCm apart, their relations to each other, and
    neither standing in a view the other must be seen in. */
bool PairHolds(const FLandmarkPlan& Plan, int32 A, const FVector2D& AtA, int32 B, const FVector2D& AtB);
/** Plan distance from At to a road, a point or a landmark (at Placed[Index]). */
double DistanceTo(const FLandmarkPlan& Plan, const FTarget& To, const FVector2D& At, const TArray<FVector2D>& Placed);
/** The walk on the ground grid from the starts, with every landmark's footprint at At and each Blocked sample in the way:
    for each landmark, the samples from a start to the ground beside it, empty when none reaches it (OutReached false). */
TArray<TArray<int32>> Walk(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, const TArray<uint8>& Blocked, TArray<bool>& OutReached,
                           TArray<uint8>* OutVisited = nullptr);
/** The landmarks (L excepted) whose footprints close in the open ground beside L, all at At: a walk cut is L or one of
    these moving. */
TArray<int32> Walling(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, int32 L);
/** The ground samples a walk from the starts reaches with no landmark in the way. */
TArray<uint8> Walkable(const FLandmarkPlan& Plan);
/** Whether any sample just off landmark L's footprint at At is set in Mask. */
bool Beside(const FLandmarkPlan& Plan, int32 L, const FVector2D& At, const TArray<uint8>& Mask);
/** The yaw facing the landmark's Faces target, else 0. */
double FacingYaw(const FLandmarkPlan& Plan, int32 L, const TArray<FVector2D>& Placed);
} // namespace McpBiome
