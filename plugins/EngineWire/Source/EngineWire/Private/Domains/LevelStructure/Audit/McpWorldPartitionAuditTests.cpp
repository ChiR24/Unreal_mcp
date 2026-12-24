// Copyright (c) 2025 EngineWire Contributors

#include "Domains/LevelStructure/Audit/McpWorldPartitionAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWorldPartitionAuditTest, "EngineWire.LevelStructure.WorldPartitionAudit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpWorldPartitionAudit::FActor At(double X, double Y, double Width, int32 Grid = 0, bool bSpatial = true)
{
    McpWorldPartitionAudit::FActor Actor;
    Actor.Name = FString::Printf(TEXT("A_%.0f_%.0f_%.0f"), X, Y, Width);
    Actor.Grid = Grid;
    Actor.Bounds = FBox2D(FVector2D(X - Width / 2, Y - Width / 2), FVector2D(X + Width / 2, Y + Width / 2));
    Actor.bSpatial = bSpatial;
    Actor.bHlodRelevant = true;
    return Actor;
}

bool Has(const McpWorldPartitionAudit::FResult& Result, const TCHAR* Kind, bool bDefect)
{
    return Result.Issues.ContainsByPredicate([&](const McpWorldPartitionAudit::FIssue& Issue) { return Issue.Kind == Kind && Issue.bDefect == bDefect; });
}
} // namespace

bool FMcpWorldPartitionAuditTest::RunTest(const FString&)
{
    using namespace McpWorldPartitionAudit;
    // Cells reached at worst: a range of 1.5 cells touches 16, and a range of a tenth of a cell 4 (the viewer at a
    // corner); none at all still loads the cell the viewer stands in.
    TestEqual(TEXT("1.5 cells of range"), CellsInRange(100.0, 150.0), int64(16));
    TestEqual(TEXT("range 0"), CellsInRange(100.0, 0.0), int64(1));
    TestEqual(TEXT("a tenth of a cell"), CellsInRange(1000.0, 100.0), int64(4));
    TestEqual(TEXT("fits a cell"), LevelFor(100.0, 100.0), 0);
    TestEqual(TEXT("just over a cell"), LevelFor(100.0, 101.0), 1);
    TestEqual(TEXT("four cells"), LevelFor(100.0, 400.0), 2);
    TestEqual(TEXT("over four cells"), LevelFor(100.0, 401.0), 3);

    // 60 actors in cell (0, 0), one in each of (5..9, 0), a 300 cm one promoted to level 2 over the first cell,
    // one on a grid the level lacks, three not spatially loaded.
    FProblem Problem;
    Problem.Grids.Add({TEXT("MainGrid"), 100.0, 150.0, false});
    for (int32 Index = 0; Index < 60; ++Index)
    {
        Problem.Actors.Add(At(50.0, 50.0, 10.0));
    }
    for (int32 Cell = 5; Cell <= 9; ++Cell)
    {
        Problem.Actors.Add(At(Cell * 100.0 + 50.0, 50.0, 10.0));
    }
    Problem.Actors.Add(At(50.0, 50.0, 300.0));
    FActor Stray = At(50.0, 50.0, 10.0, INDEX_NONE);
    Stray.GridName = TEXT("Missing");
    Problem.Actors.Add(Stray);
    for (int32 Index = 0; Index < 3; ++Index)
    {
        Problem.Actors.Add(At(0.0, 0.0, 10.0, 0, false));
    }
    Problem.MaxAlwaysLoaded = 2;
    Problem.Speed = 1000.0;
    Problem.StreamSeconds = 0.5;
    const FResult Result = Audit(Problem);
    const FGridStats& Grid = Result.Grids[0];
    TestEqual(TEXT("actors on the grid"), Grid.Actors, 66);
    TestEqual(TEXT("occupied first-level cells"), Grid.OccupiedCells, 6);
    TestEqual(TEXT("fullest cell"), Grid.MaxCellActors, 60);
    TestEqual(TEXT("loaded cells"), Grid.LoadedCells, int64(16));
    TestTrue(TEXT("area ratio"), FMath::IsNearlyEqual(Grid.LoadedAreaRatio, 16.0 * 10000.0 / (PI * 22500.0), 1e-9));
    // At (0, 0)'s centre: its 60 and the promoted actor's level-2 cell.
    TestEqual(TEXT("peak loaded"), Grid.PeakLoadedActors, 61);
    TestEqual(TEXT("promoted"), Grid.Promoted, 1);
    TestTrue(TEXT("cells per second"), FMath::IsNearlyEqual(Grid.CellsPerSecond, 30.0, 1e-9));
    TestTrue(TEXT("seconds to reach"), FMath::IsNearlyEqual(Grid.SecondsToReach, 0.15, 1e-9));
    TestEqual(TEXT("always loaded"), Result.AlwaysLoaded, 3);
    TestTrue(TEXT("hotspot note"), Has(Result, TEXT("cell_hotspot"), false));
    TestTrue(TEXT("promoted note"), Has(Result, TEXT("promoted_actors"), false));
    TestTrue(TEXT("no HLOD at all"), Has(Result, TEXT("grid_without_hlod"), true));
    TestTrue(TEXT("unknown grid"), Has(Result, TEXT("unknown_grid"), true));
    TestTrue(TEXT("outruns streaming"), Has(Result, TEXT("outruns_streaming"), true));
    TestTrue(TEXT("always loaded note"), Has(Result, TEXT("always_loaded"), false));
    TestFalse(TEXT("no coarse cells"), Has(Result, TEXT("coarse_cells"), false));

    // HLOD layers on some actors but no HLOD actors built; cells ten times the range.
    FProblem Coarse;
    Coarse.Grids.Add({TEXT("Coarse"), 1000.0, 100.0, false});
    FActor Layered = At(500.0, 500.0, 10.0);
    Layered.bHlodLayer = true;
    Coarse.Actors.Add(Layered);
    Coarse.Actors.Add(At(500.0, 500.0, 10.0));
    const FResult Second = Audit(Coarse);
    TestTrue(TEXT("coarse cells"), Has(Second, TEXT("coarse_cells"), false));
    TestTrue(TEXT("partly without HLOD"), Has(Second, TEXT("actors_without_hlod"), false));
    TestTrue(TEXT("HLOD not built"), Has(Second, TEXT("hlod_not_built"), true));
    TestFalse(TEXT("no rates without a speed"), Second.Grids[0].CellsPerSecond > 0.0);

    // A range of a million cells over a 60 by 60 block of occupied ones, measured row by row: a disk of radius 1000
    // cells touches about pi * 1000^2 of them, and from any of the block it reaches all 3600 actors, plus a promoted one
    // whose level-3 cell lies 2000 cells off, out of reach.
    TestTrue(TEXT("cells under a long range"), FMath::Abs(double(CellsInRange(1.0, 1000.0)) / (PI * 1.0e6) - 1.0) < 0.01);
    FProblem Wide;
    Wide.Grids.Add({TEXT("Wide"), 100.0, 100000.0, false});
    for (int32 Index = 0; Index < 3600; ++Index)
    {
        Wide.Actors.Add(At((Index % 60) * 100.0 + 50.0, (Index / 60) * 100.0 + 50.0, 10.0));
    }
    Wide.Actors.Add(At(200000.0, 0.0, 500.0));
    TestEqual(TEXT("every occupied cell in reach, the far promoted one not"), Audit(Wide).Grids[0].PeakLoadedActors, 3600);

    // Three actors wider than a cell: none stands on the first level, and all three are met, in one cell of 200 by 200 cm.
    FProblem Big;
    Big.Grids.Add({TEXT("Big"), 100.0, 150.0, false});
    Big.Actors.Init(At(100.0, 100.0, 150.0), 3);
    Big.Speed = 1000.0;
    const FGridStats Broad = Audit(Big).Grids[0];
    TestEqual(TEXT("big actors alone: loaded at once"), Broad.PeakLoadedActors, 3);
    TestTrue(TEXT("and those coming in a second"), FMath::IsNearlyEqual(Broad.ActorsPerSecond, 2.0 * 150.0 * 1000.0 * 3.0 / 40000.0, 1e-6));
    return true;
}
#endif
