// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Environment/Zones/McpZones.h"

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
// A shore: heights rise along X from under the water line to a hill, flat but for the hill's last columns.
TArray<McpZones::FZoneCell> Shore(int32 Width, int32 Height)
{
    TArray<McpZones::FZoneCell> Cells;
    for (int32 Y = 0; Y < Height; ++Y)
    {
        for (int32 X = 0; X < Width; ++X)
        {
            McpZones::FZoneCell& Cell = Cells.AddDefaulted_GetRef();
            Cell.bGround = !(X == Width / 2 && Y == Height / 2);  // one hole: a cell off the ground
            Cell.HeightCm = -200.0 + 100.0 * X;
            Cell.SlopeDeg = X >= Width - 2 ? 35.0 : 5.0;
            Cell.ClearanceCm = 1000.0;
        }
    }
    return Cells;
}

McpZones::FZone Zone(const TCHAR* Name, double MinZ, double MaxZ, double MaxSlope = 90.0)
{
    McpZones::FZone Out;
    Out.Name = Name;
    Out.MinHeightCm = MinZ;
    Out.MaxHeightCm = MaxZ;
    Out.MaxSlopeDeg = MaxSlope;
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpZonesTest, "EngineWire.Environment.Zones", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpZonesTest::RunTest(const FString&)
{
    using namespace McpZones;
    const double Deadline = FPlatformTime::Seconds() + 10.0;
    // Water below 0, forest kept off steep ground, water never beside forest, rock only on the steep columns.
    FZoneSpec Spec;
    Spec.Zones = {Zone(TEXT("Water"), -1.0e9, -1.0), Zone(TEXT("Meadow"), 0.0, 1.0e9, 20.0), Zone(TEXT("Forest"), 0.0, 1.0e9, 20.0),
                  Zone(TEXT("Rock"), 0.0, 1.0e9)};
    Spec.Zones[3].MinSlopeDeg = 30.0;
    Spec.Apart = {FIntPoint(0, 2)};
    const TArray<FZoneCell> Cells = Shore(12, 8);
    FZoneMap Map = Solve(Spec, Cells, 12, 8, Deadline);
    TestTrue(TEXT("a shore is zoned"), Map.bSolved);
    TestTrue(TEXT("its map keeps every rule"), Check(Spec, Map, Cells).IsClean());
    TestEqual(TEXT("the cell off the ground holds no zone"), Map.Zone[4 * 12 + 6], INDEX_NONE);
    TestEqual(TEXT("the lowest column is water"), Map.Zone[0], 0);
    TestEqual(TEXT("the steep columns are rock"), Map.Zone[11], 3);
    // No forest beside water: the third column (height 0) can only be meadow where the second is water.
    bool bForestBesideWater = false;
    for (int32 Y = 0; Y < 8; ++Y)
    {
        bForestBesideWater |= Map.Zone[Y * 12 + 1] == 0 && Map.Zone[Y * 12 + 2] == 2;
    }
    TestFalse(TEXT("forest never beside water"), bForestBesideWater);

    // A tampered map is caught: forest put beside the water, and water put on high ground.
    FZoneMap Tampered = Map;
    Tampered.Zone[2] = 2;
    Tampered.Zone[12 + 9] = 0;
    const FZoneIssues Issues = Check(Spec, Tampered, Cells);
    TestTrue(TEXT("forest beside water is found"), Issues.Touching.Num() >= 1);
    TestTrue(TEXT("water on high ground is found"), Issues.Unsuited.Contains(12 + 9));

    // Two zones each kept from itself leave only a checkerboard: every cell's zone differs from its neighbours'.
    FZoneSpec Board;
    Board.Zones = {Zone(TEXT("Black"), -1.0e9, 1.0e9), Zone(TEXT("White"), -1.0e9, 1.0e9)};
    Board.Apart = {FIntPoint(0, 0), FIntPoint(1, 1)};
    TArray<FZoneCell> Flat;
    Flat.Init({true, 0.0, 0.0, 1000.0}, 9 * 7);
    const FZoneMap Checker = Solve(Board, Flat, 9, 7, Deadline);
    TestTrue(TEXT("a checkerboard is found"), Checker.bSolved && Check(Board, Checker, Flat).IsClean());

    // One zone kept from itself on a grid wider than a cell has no layout: said so, not laid.
    FZoneSpec Lonely;
    Lonely.Zones = {Zone(TEXT("Only"), -1.0e9, 1.0e9)};
    Lonely.Apart = {FIntPoint(0, 0)};
    Lonely.Attempts = 2;
    Lonely.MaxBacktracks = 50;
    const FZoneMap None = Solve(Lonely, Flat, 9, 7, Deadline);
    TestFalse(TEXT("an impossible zoning is not laid"), None.bSolved);
    TestFalse(TEXT("and says why"), None.Why.IsEmpty());

    // Ground no zone suits is named before any solving.
    FZoneSpec High;
    High.Zones = {Zone(TEXT("Low"), -1.0e9, 0.0)};
    const FZoneMap Unsuited = Solve(High, Cells, 12, 8, Deadline);
    TestTrue(TEXT("ground no zone suits is reported"), !Unsuited.bSolved && Unsuited.Why.Contains(TEXT("suit no zone")));

    // The map read back from its reply is the same map.
    FZoneMap Back;
    FString Why;
    TestTrue(TEXT("the map reads back"), ReadMap(MapToJson(Spec, Map), Spec, Back, Why));
    TestEqual(TEXT("cell for cell"), Back.Zone, Map.Zone);
    TestEqual(TEXT("At finds a cell's zone"), Map.At(FVector2D(11 * Map.Cell, 0.0)), 3);
    return true;
}
#endif
