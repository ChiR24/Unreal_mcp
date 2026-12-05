// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Landscape/Terrain/McpTerrainCompile.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTerrainTilesTest, "EngineWire.Landscape.TerrainTiles",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: three levels make a kit of 27 tiles without saddles; a 4 x 4 tiling pinned low in one corner and high in
// the other is laid with every shared corner agreed and the pins flat at their levels; pins two levels apart side by side
// cannot be laid; the membrane pulled to the tiles puts every tile corner near its level; a tampered tile is caught.
bool FMcpTerrainTilesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpTerrainTiles;
    FTileSpec Spec;
    Spec.LevelCm = {0.0, 800.0, 1600.0};
    Spec.TileCells = 16.0;
    TestEqual(TEXT("3 flats and 12 slopes on each of two bases"), Kit(Spec).Num(), 27);
    Spec.Pins = {FIntVector(0, 0, 0), FIntVector(3, 3, 2)};
    const FTileMap Map = Solve(Spec, 64, 64, FPlatformTime::Seconds() + 10.0);
    TestTrue(TEXT("laid"), Map.bSolved && Map.Width == 4 && Map.Height == 4 && Map.Tiles.Num() == 16);
    if (!Map.bSolved)
    {
        return true;
    }
    const FTile& Low = Map.Tiles[0];
    const FTile& High = Map.Tiles[15];
    TestTrue(TEXT("the low pin is flat at 0"), Low.Shape == EShape::Flat && Low.Corners[0] == 0);
    TestTrue(TEXT("the high pin is flat at 2"), High.Shape == EShape::Flat && High.Corners[0] == 2);
    TArray<double> Flat;
    Flat.Init(0.0, 64 * 64);
    TestEqual(TEXT("every shared corner agreed"), Check(Map, Flat, 64, 64).Mismatched, 0);

    FTileSpec Apart = Spec;
    Apart.Pins = {FIntVector(0, 0, 0), FIntVector(1, 0, 2)};
    TestFalse(TEXT("pins two levels apart side by side cannot be laid"), Solve(Apart, 64, 64, FPlatformTime::Seconds() + 10.0).bSolved);

    McpTerrainCompile::FSpec Terrain;
    Terrain.Width = Terrain.Height = 64;
    Terrain.CellCm = 100.0;
    Terrain.TileTargets = Targets(Map, 64, 64);
    const McpTerrainCompile::FSurface Surface = McpTerrainCompile::Shape(Terrain);
    const FTileJudgement Judged = Check(Map, Surface.Grid.Heights, 64, 64);
    TestTrue(TEXT("every tile corner on the grid judged"), Judged.Corners == 16);
    TestTrue(TEXT("each within a quarter level of its level"), Judged.WorstCm < 200.0);
    AddInfo(FString::Printf(TEXT("worst tile corner %.1f cm off its level"), Judged.WorstCm));

    FTileMap Tampered = Map;
    Tampered.Tiles[5].Corners[0] = Tampered.Tiles[5].Corners[0] == 0 ? 1 : 0;
    TestTrue(TEXT("a tampered corner is caught"), Check(Tampered, Surface.Grid.Heights, 64, 64).Mismatched >= 1);
    return true;
}
#endif
