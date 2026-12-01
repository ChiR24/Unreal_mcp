// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
namespace McpDatalog { struct FFactSet; }

// manage_level_structure audit_world_partition (T005): a World Partition level's streaming grids and actors as plain
// data, and the arithmetic of streaming them. Actors are placed as the spatial hash places them: on the first grid
// level whose cells (the cell size doubled per level) are at least as wide as the actor, by the centre of its bounds.
// A viewer loads every cell that its loading range touches, at every level. From that: the cells loaded at worst, the
// area they cover against the range's own disk, the most actors loaded at once (with the viewer at each occupied cell's
// centre), cells far fuller than the rest, actors promoted to coarse levels, and, at a given speed, the cells and actors
// entering the range each second and the seconds a cell has to stream before the viewer reaches it.
namespace McpWorldPartitionAudit
{
struct FGrid
{
    FString Name;
    double CellSize = 25600.0;
    double LoadingRange = 25600.0;
    bool bBlockOnSlowStreaming = false;
};

struct FActor
{
    FString Name;
    int32 Grid = 0; // INDEX_NONE: it names a grid the level does not have (GridName)
    FString GridName;
    FBox2D Bounds = FBox2D(ForceInit);
    bool bSpatial = true;
    bool bHlodRelevant = false;
    bool bHlodLayer = false; // its own HLOD layer, or the level's default
};

struct FProblem
{
    TArray<FGrid> Grids;
    TArray<FActor> Actors;
    int32 HlodActors = 0;         // built HLOD actors in the level
    double Speed = 0.0;           // cm/s the viewer moves at; 0: no streaming rates
    double StreamSeconds = 0.0;   // seconds a cell takes to stream; 0: not judged
    double HotspotFactor = 4.0;   // a cell this many times fuller than the mean of the occupied ones
    int32 HotspotMin = 50;        // and at least this many actors
    int32 MaxAlwaysLoaded = 200;  // actors loaded with the level whatever the viewer
};

struct FGridStats
{
    int32 Actors = 0;
    int32 OccupiedCells = 0;       // first-level cells holding an actor
    int32 MaxCellActors = 0;
    FIntPoint HotCell = FIntPoint::ZeroValue;
    double MeanCellActors = 0.0;
    int64 LoadedCells = 0;         // first-level cells the range touches at worst
    double LoadedAreaRatio = 0.0;  // their area against the disk of the loading range
    int32 PeakLoadedActors = 0;
    int32 Promoted = 0;            // actors on a coarser level than the first
    int32 WithoutHlod = 0;         // HLOD-relevant actors with no HLOD layer
    int32 HlodRelevant = 0;
    double CellsPerSecond = 0.0;
    double ActorsPerSecond = 0.0;
    double SecondsToReach = 0.0;
};

struct FIssue
{
    FString Kind;
    FString Subject;
    FString Detail;
    bool bDefect = false;
};

struct FResult
{
    TArray<FGridStats> Grids;
    TArray<FIssue> Issues;
    int32 AlwaysLoaded = 0;
};

/** The grids measured and judged by rule set world_partition (engine E5, Resources/Rules/world_partition.dl); no
 *  issues, with OutError, when it does not load. */
FResult Audit(const FProblem& Problem, FString* OutError = nullptr);

/** The measured half of Audit: places each actor as the spatial hash does, fills each grid's LoadedCells,
 *  LoadedAreaRatio, PeakLoadedActors and streaming rates, and adds the placements and measurements to Facts. */
void Measure(const FProblem& Problem, FResult& Result, McpDatalog::FFactSet& Facts);

// The first-level cells of size CellSize that a disk of radius Range touches, at the worst place in a cell.
int64 CellsInRange(double CellSize, double Range);

// The grid level an actor of this width lands on: 0 when it fits a cell, then one per doubling.
int32 LevelFor(double CellSize, double Width);

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpWorldPartitionAudit
