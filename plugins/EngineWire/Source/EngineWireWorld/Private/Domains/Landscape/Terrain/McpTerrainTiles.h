// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Landform tiles (the plan's E3 for terrain tiles): the region cut into square tiles, each a height-level tile from a kit
// (flat, ramp, outer corner, inner corner, saddle) given by the level at its four corners, laid by wave function collapse
// with backtracking (McpModuleKit::Solve with a rule table) so that two tiles side by side agree on the two corners they
// share: the kit's sockets are the corner levels of an edge. The laid tiles give compile_terrain's membrane a target at
// every cell, the corner levels blended across each tile; peaks, ridges, valleys, pads and paths go on top. Check judges a
// map on its own: every tile a kit shape, every shared corner agreed.
namespace McpTerrainTiles
{
constexpr int32 MaxLevels = 8;

enum class EShape : uint8
{
    Flat,
    Ramp,
    Outer,    // one corner up
    Inner,    // three corners up
    Saddle,   // two opposite corners up
};

struct FTile
{
    uint8 Corners[4] = {0, 0, 0, 0};   // levels at (x0, y0), (x1, y0), (x1, y1), (x0, y1)
    EShape Shape = EShape::Flat;
    double Weight = 1.0;
};

struct FTileSpec
{
    TArray<double> LevelCm;            // each level's height in the grid's cm, rising
    TArray<double> LevelWeights;       // per level (default 1)
    double ShapeWeights[5] = {1.0, 1.0, 1.0, 1.0, 0.0};
    double TileCells = 16.0;
    TArray<FIntVector> Pins;           // (tile x, tile y, level): that tile is flat at that level
    int32 BorderLevel = INDEX_NONE;    // the outermost ring of tiles flat at this level
    int32 Seed = 1;
    int32 MaxBacktracks = 4000;
    double Weight = 0.5;               // how hard the membrane is pulled to the tiles
};

struct FTileMap
{
    int32 Width = 0, Height = 0;        // tiles
    double TileCells = 16.0;
    double OriginX = 0.0, OriginY = 0.0;  // the first tile's (x0, y0) corner, in cells
    TArray<double> LevelCm;
    TArray<FTile> Tiles;                // per tile, X fastest
    bool bSolved = false;
    int32 Backtracks = 0;
    FString Why;
};

/** The kit: every tile whose corners lie on one level or the next, of the shapes ShapeWeights keeps. */
TArray<FTile> Kit(const FTileSpec& Spec);
/** The tiles laid over a W x H grid of cells (vertices) by the collapse, before Deadline (FPlatformTime::Seconds()). */
FTileMap Solve(const FTileSpec& Spec, int32 W, int32 H, double Deadline);
/** The tiles' target height at each of the W x H cells, the corner levels blended bilinearly across each tile. */
TArray<double> Targets(const FTileMap& Map, int32 W, int32 H);

struct FTileJudgement
{
    int32 Mismatched = 0;   // tiles not a kit shape, and shared corners two tiles disagree on
    int32 Corners = 0;      // tile corners judged on the heights
    double WorstCm = 0.0;   // the most a judged corner's height is off its level
    double WorstX = 0.0, WorstY = 0.0;
};

/** The map judged on its own (shapes, shared corners) and on Heights (W x H, cells): each tile corner inside the grid
    against its level. */
FTileJudgement Check(const FTileMap& Map, const TArray<double>& Heights, int32 W, int32 H);
} // namespace McpTerrainTiles
