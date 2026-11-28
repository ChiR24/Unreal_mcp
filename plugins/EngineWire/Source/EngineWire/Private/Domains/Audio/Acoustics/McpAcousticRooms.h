// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A level's air cut into acoustic rooms. The air is a voxel grid (solid, air, outside air). Its exact Euclidean
// distance to the nearest solid cell (Felzenszwalb and Huttenlocher 2012, separable lower envelopes) is high in the
// middle of a room and low in a doorway. Rooms are the basins of that distance read by persistence (as ToMATo
// clusters, Chazal et al. 2013): cells join in order of falling distance, and two basins meeting at a saddle merge
// only when the passage there is at least MergeRatio of the smaller room's own radius, so a doorway separates two
// rooms and an alcove or a bend stays part of its room. What is left between rooms and to the outside are portals.
namespace McpAcousticRooms
{
enum class ECell : uint8
{
    Solid = 0,
    Air = 1,
    Outside = 2, // air under open sky or at the edge of the region: not part of any room
};

struct FGrid
{
    FTransform Frame;          // the grid's own axes (yaw only) and origin, the corner of cell 0
    double Cell = 25.0;        // cm
    FIntVector Size = FIntVector(0, 0, 0);
    TArray<ECell> Cells;
    int32 Index(int32 X, int32 Y, int32 Z) const { return X + Size.X * (Y + Size.Y * Z); }
    FIntVector Coord(int32 Index) const { return FIntVector(Index % Size.X, (Index / Size.X) % Size.Y, Index / (Size.X * Size.Y)); }
    FVector Centre(int32 Index) const;
    bool Inside(int32 X, int32 Y, int32 Z) const { return X >= 0 && Y >= 0 && Z >= 0 && X < Size.X && Y < Size.Y && Z < Size.Z; }
};

/** A face-adjacent boundary between two rooms (B = INDEX_NONE: the outside). */
struct FPortal
{
    int32 A = INDEX_NONE;
    int32 B = INDEX_NONE;
    int32 Faces = 0;
    FVector Centre = FVector::ZeroVector;
    double AreaM2 = 0.0;
};

struct FRoom
{
    TArray<int32> Cells;
    int32 Peak = INDEX_NONE;       // the cell farthest from every surface: where its listener stands
    double RadiusCm = 0.0;         // that distance
    double VolumeM3 = 0.0;
    FBox Bounds = FBox(ForceInit); // in the grid's frame, cm
};

struct FSegmentation
{
    TArray<int32> Label;           // per cell: its room, or INDEX_NONE
    TArray<FRoom> Rooms;
    TArray<FPortal> Portals;
    TArray<float> Distance;        // per cell: cm to the nearest solid cell
};

/** Exact distance (in cells) from every cell to the nearest solid one. */
TArray<float> DistanceToSolid(const FGrid& Grid);

/** The rooms of the air cells (not outside); rooms under MinVolumeM3 are left unlabelled. */
FSegmentation Segment(const FGrid& Grid, double MergeRatio, double MinVolumeM3);

/** Axis boxes (grid frame, cm) covering a room's cells: greedy maximal boxes, largest first, until Share of its cells
 *  is covered or MaxBoxes are used. OutCovered is the share covered. */
TArray<FBox> CoverBoxes(const FGrid& Grid, const FSegmentation& Segmentation, int32 Room, double Share, int32 MaxBoxes, double& OutCovered);
} // namespace McpAcousticRooms
