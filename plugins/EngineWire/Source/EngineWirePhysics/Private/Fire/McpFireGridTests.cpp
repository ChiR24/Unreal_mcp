// Copyright (c) 2025 EngineWire Contributors
//
// The fire grid's own sums.
//   GridSize: a region whose cell count passes int32 is refused before any count is made (16.4 km at 25 cm cells is
//   65536 cells a side, whose square is 2^32 and so 0 in int32; 1250 km is 50001 a side, whose square wraps negative),
//   as are a side past the cap, a non-finite or non-positive size and a cell size outside its range; regions at and
//   under the cap are sized and centred.

#include "Fire/McpFire.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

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
#endif
