// Copyright (c) 2025 EngineWire Contributors
//
// The fire grid's own sums.
//   GridSize: a region whose cell count passes int32 is refused before any count is made (16.4 km at 25 cm cells is
//   65536 cells a side, whose square is 2^32 and so 0 in int32; 1250 km is 50001 a side, whose square wraps negative),
//   as are a side past the cap, a non-finite or non-positive size and a cell size outside its range; regions at and
//   under the cap are sized and centred.
//   Proof: a box across short grass's moisture of extinction (12%) is settled in one box (its wettest weather never
//   reaches the watch, so no cut can bound it) instead of cut to maxBoxes; a spent budget leaves the whole box's proof
//   and its centre's sample, stopped by budgetMs; given time, the box is cut and every sample lies inside the proof.
//   Slope: the grass at a barn's door (a 6 m roof, not burnable) lies level, not at a slope of 3; on a 30% hill the same
//   cell keeps the hill's 0.3, from the side that is ground; with no barn the slope is the hill's, edge cells included.

#include "Fire/McpFire.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "McpPhysicsLatent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFireProofTest, "EngineWire.Physics.Fire.Proof", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFireSlopeTest, "EngineWire.Physics.Fire.Slope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFireGridSizeTest, "EngineWire.Physics.Fire.GridSize", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpFireGridSizeTest::RunTest(const FString& Parameters)
{
    using namespace McpFire;
    struct FRefused
    {
        FVector Size;
        double CellCm;
        const TCHAR* Names; // what the refusal must say
    };
    const double Inf = HUGE_VAL, NaN = FMath::Sqrt(-1.0);
    const FRefused Refused[] = {
        {FVector(1638375.0, 1638375.0, 0.0), 25.0, TEXT("65536 by 65536 cells")}, // the review's 16.4 km at 25 cm
        {FVector(1250000.0, 1250000.0, 0.0), 25.0, TEXT("50001 by 50001 cells")}, // a side between 46341 and 65536
        {FVector(1638375.0, 2000.0, 0.0), 25.0, TEXT("65536 by 81 cells")},
        {FVector(8000.0, 8000.0, 0.0), 100.0, TEXT("81 by 81 cells")},             // 6561: just past the cap
        {FVector(1e300, 1e300, 0.0), 2000.0, TEXT("at most 6400")},
        {FVector(Inf, 4000.0, 0.0), 100.0, TEXT("finite sizes above 0")},
        {FVector(4000.0, -4000.0, 0.0), 100.0, TEXT("finite sizes above 0")},
        {FVector(4000.0, 0.0, 0.0), 100.0, TEXT("finite sizes above 0")},
        {FVector(4000.0, 4000.0, 0.0), 10.0, TEXT("cellCm must lie in [25, 2000]")},
        {FVector(4000.0, 4000.0, 0.0), Inf, TEXT("cellCm must lie in [25, 2000]")},
        {FVector(4000.0, 4000.0, 0.0), NaN, TEXT("cellCm must lie in [25, 2000]")},
    };
    for (const FRefused& R : Refused)
    {
        FGrid G;
        FString Why;
        TestFalse(FString::Printf(TEXT("sizeCm %g by %g at cellCm %g is refused"), R.Size.X, R.Size.Y, R.CellCm), SizeGrid(FVector::ZeroVector, R.Size, R.CellCm, G, Why));
        TestTrue(FString::Printf(TEXT("the refusal of sizeCm %g by %g at cellCm %g says '%s': %s"), R.Size.X, R.Size.Y, R.CellCm, R.Names, *Why), Why.Contains(R.Names));
        TestEqual(TEXT("a refused grid has no cells"), G.Num(), 0);
    }
    FGrid G;
    FString Why;
    TestFalse(TEXT("a centre that is not finite is refused"), SizeGrid(FVector(Inf, 0.0, 0.0), FVector(4000.0, 4000.0, 0.0), 100.0, G, Why));

    TestTrue(TEXT("the default region is sized"), SizeGrid(FVector(500.0, -300.0, 120.0), FVector(4000.0, 4000.0, 0.0), 100.0, G, Why));
    TestEqual(TEXT("4000 cm at 100 cm cells is 41 a side"), G.Nx, 41);
    TestEqual(TEXT("and 41 the other side"), G.Ny, 41);
    TestTrue(TEXT("the grid is centred on the centre"), G.Origin.Equals(FVector(-1500.0, -2300.0, 120.0)));
    TestEqual(TEXT("the centre's cell is the middle one"), G.CellAt(500.0, -300.0), 20 * 41 + 20);
    TestEqual(TEXT("a point 16.4 km away is in no cell"), G.CellAt(1638375.0, 1638375.0), -1);
    TestEqual(TEXT("a point that is not a number is in no cell"), G.CellAt(NaN, 0.0), -1);

    TestTrue(TEXT("80 by 80 cells, the cap, is sized"), SizeGrid(FVector::ZeroVector, FVector(7900.0, 7900.0, 0.0), 100.0, G, Why));
    TestEqual(TEXT("80 by 80 cells"), G.Num(), MaxCells);
    TestTrue(TEXT("a long thin region under the cap is sized"), SizeGrid(FVector::ZeroVector, FVector(6398000.0, 1.0, 0.0), 2000.0, G, Why));
    TestEqual(TEXT("3200 cells long"), G.Nx, 3200);
    TestEqual(TEXT("and 2 wide (each side at least 2)"), G.Ny, 2);
    return true;
}

namespace
{
/** 9 by 9 cells of short grass, 1 m a side, rising Rise cm a cell along +X; with bBarn a 6 m barn (not burnable) at
 *  x 5 to 6, y 3 to 5. */
McpFire::FGrid FireSlopeTestGrid(double Rise, bool bBarn)
{
    using namespace McpFire;
    FGrid G;
    G.Nx = 9, G.Ny = 9, G.CellCm = 100.0;
    G.Beds.AddDefaulted();
    FuelBed(1, G.Beds[0]);
    G.Fuel.Init(0, G.Num()), G.Z.Init(0.0, G.Num());
    for (int32 C = 0; C < G.Num(); ++C)
    {
        const int32 Ix = C % G.Nx, Iy = C / G.Nx;
        G.Z[C] = Rise * Ix;
        if (bBarn && Ix >= 5 && Ix <= 6 && Iy >= 3 && Iy <= 5)
        {
            G.Fuel[C] = -1, G.Z[C] += 600.0;
        }
    }
    G.Ignitions.Add(4 * G.Nx + 1);
    Connect(G);
    return G;
}
} // namespace

bool FMcpFireSlopeTest::RunTest(const FString& Parameters)
{
    using namespace McpFire;
    const int32 Door = 4 * 9 + 4, Edge = 4 * 9;
    const FGrid Flat = FireSlopeTestGrid(0.0, true);
    TestTrue(FString::Printf(TEXT("the grass at the barn door lies level, not at %g"), Flat.Ground[Door].Gx), FMath::IsNearlyZero(Flat.Ground[Door].Gx) && FMath::IsNearlyZero(Flat.Ground[Door].Gy));
    TestTrue(FString::Printf(TEXT("and has no slope factor, not %g"), Flat.Ground[Door].PhiS), FMath::IsNearlyZero(Flat.Ground[Door].PhiS));
    const FGrid Hill = FireSlopeTestGrid(30.0, true);
    TestTrue(FString::Printf(TEXT("on a 30%% hill the barn door keeps the hill's slope 0.3, not %g"), Hill.Ground[Door].Gx), FMath::IsNearlyEqual(Hill.Ground[Door].Gx, 0.3, 1e-9));
    const FGrid Open = FireSlopeTestGrid(30.0, false);
    TestTrue(TEXT("with no barn the hill's slope, central"), FMath::IsNearlyEqual(Open.Ground[Door].Gx, 0.3, 1e-9) && FMath::IsNearlyZero(Open.Ground[Door].Gy));
    TestTrue(TEXT("and at the grid's edge, from its one side"), FMath::IsNearlyEqual(Open.Ground[Edge].Gx, 0.3, 1e-9));
    TestTrue(TEXT("the hill's slope factor is the fuel's own at tan 0.3"), FMath::IsNearlyEqual(Open.Ground[Door].PhiS, Open.Beds[0].PhiSCoef * 0.09, 1e-9));
    return true;
}

bool FMcpFireProofTest::RunTest(const FString& Parameters)
{
    using namespace McpFire;
    const FGrid G = FireSlopeTestGrid(0.0, false);
    const int32 Watch = 4 * 9 + 7;
    // short grass from 6% to 20% dead moisture: past 12% it does not burn
    FWeatherBox Wet;
    Wet.Lo[AxisM1] = 0.06, Wet.Hi[AxisM1] = 0.20;
    const FBounds Settled = Prove(G, Wet, {Watch}, 64, 0.01, 16, McpPhysicsLatent::FDeadline(600.0));
    TestTrue(TEXT("the dry part of the box may bring the fire to the watch"), Settled.Lo[Watch] < Never);
    TestTrue(TEXT("the wet part never does"), Settled.Hi[Watch] >= Never);
    TestEqual(TEXT("settled in one box: no cut bounds a weather that never burns"), Settled.Boxes, 1);
    TestEqual(TEXT("stopped by the tolerance, not by maxBoxes"), FString(Settled.StoppedBy), FString(TEXT("tolerance")));
    TestEqual(TEXT("every sample inside the proof"), Settled.Outside, 0);

    FWeatherBox Range;
    Range.Lo[AxisM1] = 0.04, Range.Hi[AxisM1] = 0.09, Range.Hi[AxisWind] = 4.0;
    const FBounds Spent = Prove(G, Range, {Watch}, 64, 1e-4, 64, McpPhysicsLatent::FDeadline(0.0));
    TestEqual(TEXT("a spent budget: the whole box only"), Spent.Boxes, 1);
    TestEqual(TEXT("and its centre's sample only"), Spent.Samples, 1);
    TestEqual(TEXT("stopped by the budget"), FString(Spent.StoppedBy), FString(TEXT("budgetMs")));
    TestTrue(TEXT("still a proof: the watch bounded"), Spent.Hi[Watch] < Never && Spent.Outside == 0);
    const FBounds Given = Prove(G, Range, {Watch}, 64, 1e-4, 64, McpPhysicsLatent::FDeadline(600.0));
    TestEqual(TEXT("given time, cut to maxBoxes"), Given.Boxes, 64);
    TestEqual(TEXT("every sample run"), Given.Samples, 64);
    TestEqual(TEXT("each inside the proof"), Given.Outside, 0);
    TestTrue(TEXT("whose bounds are no wider than the whole box's"), Given.Lo[Watch] >= Spent.Lo[Watch] && Given.Hi[Watch] <= Spent.Hi[Watch]);
    return true;
}
#endif
