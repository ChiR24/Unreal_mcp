// Copyright (c) 2025 EngineWire Contributors

#include "Biome/McpBiomeLandmarks.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBiomeLandmarkTest, "EngineWire.PCG.BiomeLandmarks",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// 100 x 100 m sampled every metre: flat up to X = 50 m, 20 degrees past it; a road north along X = 10 m.
McpBiome::FLandmarkPlan LandmarkTestPlan()
{
    using namespace McpBiome;
    FLandmarkPlan Plan;
    Plan.Ground.Cell = 100.0;
    Plan.Ground.Width = Plan.Ground.Height = 101;
    const double Tilt = FMath::DegreesToRadians(20.0);
    for (int32 Y = 0; Y < 101; ++Y)
    {
        for (int32 X = 0; X < 101; ++X)
        {
            Plan.Ground.Z.Add(X > 50 ? (X - 50) * 100.0 * FMath::Tan(Tilt) : 0.0);
            Plan.Ground.Normal.Add(X > 50 ? FVector(-FMath::Sin(Tilt), 0.0, FMath::Cos(Tilt)) : FVector::UpVector);
            Plan.Ground.Valid.Add(1);
        }
    }
    FRoad Road;
    Road.Points = {FVector(1000, 0, 0), FVector(1000, 10000, 0)};
    Plan.Roads.Add(Road);
    const auto Mark = [](const TCHAR* Name, double Radius)
    {
        FLandmark Out;
        Out.Name = Name;
        Out.RadiusCm = Radius;
        return Out;
    };
    Plan.Landmarks = {Mark(TEXT("Camp"), 300.0), Mark(TEXT("Tower"), 200.0), Mark(TEXT("Well"), 150.0)};
    FRelation NearRoad, FarCamp, NearCamp;
    NearRoad.MaxCm = 1200.0;
    FarCamp.To = {FTarget::EKind::Landmark, 0};
    FarCamp.MinCm = 3000.0;
    NearCamp.To = {FTarget::EKind::Landmark, 0};
    NearCamp.MaxCm = 900.0;
    Plan.Landmarks[0].Relations.Add(NearRoad);
    Plan.Landmarks[0].bFaces = true;
    Plan.Landmarks[1].Relations.Add(FarCamp);
    Plan.Landmarks[1].SeenFrom.Add(FVector(500.0, 500.0, 170.0));
    Plan.Landmarks[2].Relations.Add(NearCamp);
    Plan.AnnealSteps = 200;
    return Plan;
}
} // namespace

// Known layouts: on a half-flat, half-steep hectare with a road, a camp near the road and facing it, a tower at least
// 30 m from the camp and seen from a point, and a well within 9 m of the camp are laid with every rule held, on the
// flat half, reachable, and proved optimal; annealing never costs more than the solver's layout. A well asked to stand
// within 1 m of the camp (their footprints and the gap need 6.5 m) has no layout, and the answer names that pair. A
// landmark asked to stand in a walled yard no walk reaches fits nowhere for its reachable rule. With candidates 20 m
// apart, a well 7.5 m from the camp is laid on a finer grid.
bool FMcpBiomeLandmarkTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBiome;
    FString NoSolver;
    if (!McpCpSat::Available(NoSolver))
    {
        AddWarning(FString::Printf(TEXT("CP-SAT is not here (%s): the landmark layouts were not solved"), *NoSolver));
        return true;
    }
    const FLandmarkPlan Plan = LandmarkTestPlan();
    const FLandmarkSolve Laid = PlaceLandmarks(Plan);
    TestTrue(TEXT("laid, proved optimal"), Laid.bPlaced && Laid.bOptimal && Laid.Poses.Num() == 3);
    if (!Laid.bPlaced || Laid.Poses.Num() != 3)
    {
        AddError(Laid.Why);
        return true;
    }
    TArray<FVector2D> At;
    for (const FLandmarkPose& Pose : Laid.Poses)
    {
        At.Add(FVector2D(Pose.Location));
    }
    for (int32 L = 0; L < 3; ++L)
    {
        double Z = 0.0, Slope = 0.0;
        const TCHAR* Why = TEXT("");
        TestTrue(FString::Printf(TEXT("%s holds its own rules"), *Plan.Landmarks[L].Name), LandmarkFits(Plan, L, At[L], Z, Slope, &Why));
        TestTrue(FString::Printf(TEXT("%s on the flat half"), *Plan.Landmarks[L].Name), Slope <= 8.0 && At[L].X + Plan.Landmarks[L].RadiusCm <= 5100.0);
    }
    TestTrue(TEXT("the camp within 12 m of the road"), FMath::Abs(At[0].X - 1000.0) <= 1200.0 && FMath::Abs(At[0].X - 1000.0) >= 300.0);
    TestTrue(TEXT("the tower 30 m from the camp"), FVector2D::Distance(At[0], At[1]) >= 3000.0);
    TestTrue(TEXT("the well within 9 m of it"), FVector2D::Distance(At[0], At[2]) <= 900.0);
    TestTrue(TEXT("every pair holds"), PairHolds(Plan, 0, At[0], 1, At[1]) && PairHolds(Plan, 0, At[0], 2, At[2]) && PairHolds(Plan, 1, At[1], 2, At[2]));
    TestTrue(TEXT("each walked to from the road"), AllReached(Plan, At) && Laid.Paths.Num() == 3 && Laid.Paths[1].Num() > 0);
    TestTrue(TEXT("the camp faces the road"), FMath::Cos(FMath::DegreesToRadians(Laid.Poses[0].Yaw)) * (1000.0 - At[0].X) > 0.0);
    TestTrue(TEXT("annealing costs no more than the solver's layout"), Laid.Cost <= Laid.SolverCost + 1e-6);

    FLandmarkPlan Tight = Plan;
    Tight.Landmarks[2].Relations[0].MaxCm = 100.0;
    const FLandmarkSolve None = PlaceLandmarks(Tight);
    TestTrue(TEXT("a well 1 m from the camp has no layout, and the pair is named"), !None.bPlaced && None.Why.Contains(TEXT("'Camp' with 'Well'")));
    Tight.Seconds = 0.5; // too short for the finest grid: the pair a coarser one ruled out is named all the same
    const FLandmarkSolve Hurried = PlaceLandmarks(Tight);
    TestTrue(FString::Printf(TEXT("and named when time runs out on a finer grid: %s"), *Hurried.Why), !Hurried.bPlaced && Hurried.Why.Contains(TEXT("'Camp' with 'Well'")));

    // Few candidates (about 20 m apart) and a well 6.5 to 7.5 m from the camp: no two coarse spots are that far apart,
    // so the layout is found on a finer grid (round the spots each fit at, then the whole ground).
    FLandmarkPlan Coarse = Plan;
    Coarse.MaxCandidates = 25;
    Coarse.Landmarks[2].Relations[0].MaxCm = 750.0;
    const FLandmarkSolve Refined = PlaceLandmarks(Coarse);
    TestTrue(TEXT("a well between the coarse spots is laid on a finer grid"), Refined.bPlaced && Refined.Refinements >= 1);
    if (Refined.bPlaced && Refined.Poses.Num() == 3)
    {
        TestTrue(TEXT("within 7.5 m of the camp"), FVector2D::Distance(FVector2D(Refined.Poses[0].Location), FVector2D(Refined.Poses[2].Location)) <= 750.0);
    }

    FLandmarkPlan Yard = Plan;
    Yard.Landmarks = {Plan.Landmarks[2]};
    Yard.Landmarks[0].Relations = {FRelation{{FTarget::EKind::Point, INDEX_NONE, FVector(3000, 5000, 0)}, 0.0, 200.0}};
    for (int32 Y = 40; Y <= 60; ++Y)
    {
        for (int32 X = 20; X <= 40; ++X)
        {
            Yard.Ground.Valid[Y * 101 + X] = (X == 20 || X == 40 || Y == 40 || Y == 60) ? 0 : 1;
        }
    }
    const FLandmarkSolve Walled = PlaceLandmarks(Yard);
    TestTrue(TEXT("a walled yard no walk reaches: its reachable rule"), !Walled.bPlaced && Walled.Why.Contains(TEXT("reachable")));
    return true;
}
#endif
