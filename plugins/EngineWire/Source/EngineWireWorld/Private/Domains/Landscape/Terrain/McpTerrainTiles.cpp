// Copyright (c) 2025 EngineWire Contributors
//
// Landform tiles laid by the collapse (McpTerrainTiles.h): the kit, its corner sockets as a rule table, pins and a border
// as each cell's allowed pieces, the targets blended from the laid corners, and the map judged on its own.

#include "Domains/Landscape/Terrain/McpTerrainTiles.h"

#include "Domains/Environment/Modules/McpModuleKit.h"

namespace McpTerrainTiles
{
namespace
{
constexpr int32 OtherShapes = MaxLevels;   // the module class of every tile that is not flat; flat at level l is class l

EShape ShapeOf(const uint8 Corners[4])
{
    const uint8 Base = FMath::Min(FMath::Min(Corners[0], Corners[1]), FMath::Min(Corners[2], Corners[3]));
    int32 Up = 0;
    for (int32 Index = 0; Index < 4; ++Index)
    {
        Up += Corners[Index] > Base ? 1 : 0;
    }
    const bool bOpposite = Up == 2 && (Corners[0] > Base) == (Corners[2] > Base);
    return Up == 0 ? EShape::Flat : Up == 1 ? EShape::Outer : Up == 3 ? EShape::Inner : bOpposite ? EShape::Saddle : EShape::Ramp;
}

// The two corners of A's edge on Side against the two of B's edge facing it: +X, -X, +Y, -Y.
bool EdgesAgree(const FTile& A, int32 Side, const FTile& B)
{
    static const int32 Own[4][2] = {{1, 2}, {0, 3}, {3, 2}, {0, 1}};
    static const int32 Their[4][2] = {{0, 3}, {1, 2}, {0, 1}, {3, 2}};
    return A.Corners[Own[Side][0]] == B.Corners[Their[Side][0]] && A.Corners[Own[Side][1]] == B.Corners[Their[Side][1]];
}

bool IsKitShape(const FTile& Tile)
{
    const uint8 Low = FMath::Min(FMath::Min(Tile.Corners[0], Tile.Corners[1]), FMath::Min(Tile.Corners[2], Tile.Corners[3]));
    const uint8 High = FMath::Max(FMath::Max(Tile.Corners[0], Tile.Corners[1]), FMath::Max(Tile.Corners[2], Tile.Corners[3]));
    return High - Low <= 1;
}
} // namespace

TArray<FTile> Kit(const FTileSpec& Spec)
{
    TArray<FTile> Out;
    const int32 Levels = FMath::Min(Spec.LevelCm.Num(), MaxLevels);
    for (int32 Base = 0; Base < Levels; ++Base)
    {
        // Flat at Base, then every tile with its corners on Base or Base + 1 and at least one up.
        for (int32 Mask = 0; Mask < (Base + 1 < Levels ? 15 : 1); ++Mask)   // 15 (all up) is the next level's flat
        {
            FTile Tile;
            for (int32 Index = 0; Index < 4; ++Index)
            {
                Tile.Corners[Index] = static_cast<uint8>(Base + ((Mask >> Index) & 1));
            }
            Tile.Shape = ShapeOf(Tile.Corners);
            const double LevelWeight = (Spec.LevelWeights.IsValidIndex(Base) ? Spec.LevelWeights[Base] : 1.0);
            Tile.Weight = Spec.ShapeWeights[static_cast<int32>(Tile.Shape)] * LevelWeight;
            if (Tile.Weight > 0.0)
            {
                Out.Add(Tile);
            }
        }
    }
    return Out;
}

FTileMap Solve(const FTileSpec& Spec, int32 W, int32 H, double Deadline)
{
    FTileMap Map;
    Map.TileCells = FMath::Max(Spec.TileCells, 1.0);
    Map.Width = FMath::Max(1, FMath::CeilToInt((W - 1) / Map.TileCells));
    Map.Height = FMath::Max(1, FMath::CeilToInt((H - 1) / Map.TileCells));
    Map.LevelCm = Spec.LevelCm;
    const TArray<FTile> Kit = McpTerrainTiles::Kit(Spec);
    if (Spec.LevelCm.Num() < 1 || Spec.LevelCm.Num() > MaxLevels || Kit.Num() == 0)
    {
        Map.Why = FString::Printf(TEXT("tiles need 1 to %d levels and a shape weight above 0"), MaxLevels);
        return Map;
    }
    McpModuleKit::FModuleProblem In;
    In.Size = FIntVector(Map.Width, Map.Height, 1);
    In.Seed = Spec.Seed;
    In.MaxBacktracks = Spec.MaxBacktracks;
    In.Deadline = Deadline;
    for (bool& bOpen : In.OpenSide)
    {
        bOpen = true;
    }
    for (const FTile& Tile : Kit)
    {
        McpModuleKit::FModuleVariant& Variant = In.Variants.AddDefaulted_GetRef();
        Variant.Module = Tile.Shape == EShape::Flat ? Tile.Corners[0] : OtherShapes;
        Variant.Weight = Tile.Weight;
    }
    const int32 V = Kit.Num();
    In.Adjacency.Init(1, 6 * V * V);
    for (int32 Side = 0; Side < 4; ++Side)
    {
        for (int32 A = 0; A < V; ++A)
        {
            for (int32 B = 0; B < V; ++B)
            {
                In.Adjacency[(Side * V + A) * V + B] = EdgesAgree(Kit[A], Side, Kit[B]) ? 1 : 0;
            }
        }
    }
    // A pinned tile and the border ring may be only the flat tile of their level.
    if (Spec.Pins.Num() > 0 || Spec.BorderLevel != INDEX_NONE)
    {
        In.CellPieces.Init((uint64(1) << (OtherShapes + 1)) - 1, Map.Width * Map.Height);
        for (int32 Y = 0; Y < Map.Height && Spec.BorderLevel != INDEX_NONE; ++Y)
        {
            for (int32 X = 0; X < Map.Width; ++X)
            {
                const bool bRing = X == 0 || Y == 0 || X == Map.Width - 1 || Y == Map.Height - 1;
                In.CellPieces[Y * Map.Width + X] = bRing ? uint64(1) << Spec.BorderLevel : In.CellPieces[Y * Map.Width + X];
            }
        }
        for (const FIntVector& Pin : Spec.Pins)
        {
            if (Pin.X >= 0 && Pin.Y >= 0 && Pin.X < Map.Width && Pin.Y < Map.Height)
            {
                In.CellPieces[Pin.Y * Map.Width + Pin.X] &= uint64(1) << Pin.Z;
            }
        }
    }
    const McpModuleKit::FModuleLayout Layout = McpModuleKit::Solve(In);
    Map.bSolved = Layout.bSolved;
    Map.Backtracks = Layout.Backtracks;
    Map.Why = Layout.bSolved ? FString() : TEXT("no tiling agrees on every shared corner with the pins and border asked (a pin two levels from a neighbour pin needs a tile between per level)");
    for (int32 Cell = 0; Cell < Layout.Placed.Num() && Layout.bSolved; ++Cell)
    {
        Map.Tiles.Add(Kit[Layout.Placed[Cell]]);
    }
    return Map;
}

TArray<double> Targets(const FTileMap& Map, int32 W, int32 H)
{
    TArray<double> Out;
    Out.Init(0.0, W * H);
    for (int32 Y = 0; Y < H && Map.Tiles.Num() == Map.Width * Map.Height; ++Y)
    {
        for (int32 X = 0; X < W; ++X)
        {
            const double U = (X - Map.OriginX) / Map.TileCells, V = (Y - Map.OriginY) / Map.TileCells;
            const int32 TX = FMath::Clamp(FMath::FloorToInt(U), 0, Map.Width - 1), TY = FMath::Clamp(FMath::FloorToInt(V), 0, Map.Height - 1);
            const FTile& Tile = Map.Tiles[TY * Map.Width + TX];
            const double FX = FMath::Clamp(U - TX, 0.0, 1.0), FY = FMath::Clamp(V - TY, 0.0, 1.0);
            const auto Level = [&](int32 Corner) { return Map.LevelCm[FMath::Min<int32>(Tile.Corners[Corner], Map.LevelCm.Num() - 1)]; };
            Out[Y * W + X] = FMath::Lerp(FMath::Lerp(Level(0), Level(1), FX), FMath::Lerp(Level(3), Level(2), FX), FY);
        }
    }
    return Out;
}

FTileJudgement Check(const FTileMap& Map, const TArray<double>& Heights, int32 W, int32 H)
{
    FTileJudgement Out;
    static const int32 CornerX[4] = {0, 1, 1, 0}, CornerY[4] = {0, 0, 1, 1};
    for (int32 TY = 0; TY < Map.Height; ++TY)
    {
        for (int32 TX = 0; TX < Map.Width; ++TX)
        {
            const FTile& Tile = Map.Tiles[TY * Map.Width + TX];
            const bool bOwnLevels = Tile.Corners[0] < Map.LevelCm.Num() && Tile.Corners[1] < Map.LevelCm.Num() && Tile.Corners[2] < Map.LevelCm.Num() && Tile.Corners[3] < Map.LevelCm.Num();
            Out.Mismatched += IsKitShape(Tile) && bOwnLevels ? 0 : 1;
            Out.Mismatched += TX + 1 < Map.Width && !EdgesAgree(Tile, 0, Map.Tiles[TY * Map.Width + TX + 1]) ? 1 : 0;
            Out.Mismatched += TY + 1 < Map.Height && !EdgesAgree(Tile, 2, Map.Tiles[(TY + 1) * Map.Width + TX]) ? 1 : 0;
            for (int32 Corner = 0; Corner < 4 && bOwnLevels; ++Corner)
            {
                // Each corner once: from the tile it is the (x0, y0) corner of, or from the last row or column.
                if ((CornerX[Corner] && TX + 1 < Map.Width) || (CornerY[Corner] && TY + 1 < Map.Height))
                {
                    continue;
                }
                const double X = Map.OriginX + (TX + CornerX[Corner]) * Map.TileCells, Y = Map.OriginY + (TY + CornerY[Corner]) * Map.TileCells;
                const int32 CX = FMath::RoundToInt(X), CY = FMath::RoundToInt(Y);
                if (CX < 0 || CY < 0 || CX >= W || CY >= H)
                {
                    continue;
                }
                const double Off = FMath::Abs(Heights[CY * W + CX] - Map.LevelCm[Tile.Corners[Corner]]);
                ++Out.Corners;
                if (Off > Out.WorstCm)
                {
                    Out.WorstCm = Off;
                    Out.WorstX = CX;
                    Out.WorstY = CY;
                }
            }
        }
    }
    return Out;
}
} // namespace McpTerrainTiles
