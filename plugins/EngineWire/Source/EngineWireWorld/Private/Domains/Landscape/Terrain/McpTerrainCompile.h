// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Landscape/Erosion/McpTerrainErosion.h"
#include "Domains/Landscape/Terrain/McpTerrainTiles.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Terrain from landforms, the part of compile_terrain and audit_terrain that never touches the engine. Landforms are
// constraints on a height grid: peaks, ridges and valleys are soft targets, pads (flat building plots) and walkable paths
// hard ones. The surface is the thin membrane through them, min sum W (h - T)^2 + |grad h|^2 (the diffusion surface of
// Hnaidi et al. 2010, "Feature based terrain generation using diffusion equation"), solved coarse to fine by
// Gauss-Seidel; noise is added where nothing holds the ground, erosion runs, and the hard cells are put back with the
// ground between them and the eroded terrain solved again, so a pad stays flat and a path stays under its grade.
namespace McpTerrainCompile
{
struct FPoint2
{
    double X = 0.0;
    double Y = 0.0;
};

struct FLine
{
    TArray<FPoint2> Points;   // in cells
    double HeightCm = 0.0;    // ridges and valleys: the crest or floor height
    double WidthCells = 4.0;  // full width: a ridge's or valley's base, a path's tread
    double MaxGrade = 0.1;    // paths: rise over run
};

struct FBump
{
    FPoint2 At;               // in cells
    double HeightCm = 0.0;    // peak: summit height; pad: its floor
    double RadiusCells = 10.0;
};

struct FSpec
{
    int32 Width = 0;
    int32 Height = 0;
    double CellCm = 100.0;
    double BaseCm = 0.0;
    TArray<FBump> Peaks;
    TArray<FLine> Ridges;
    TArray<FLine> Valleys;
    TArray<FBump> Pads;
    TArray<FLine> Paths;
    double RoughnessCm = 0.0;        // noise amplitude where nothing holds the ground
    double FeatureCells = 40.0;      // the noise's largest wavelength
    int32 Seed = 0;
    double BlendCells = 6.0;         // the ring round hard cells solved again after erosion
    TArray<double> Start;            // the existing heights (Width x Height), or empty for BaseCm everywhere
    TArray<double> Border;           // the ground round the region (Width x Height): a held border keeps it, from fromZ too
    bool bHoldBorder = false;        // the outermost cells keep the ground's heights (hard 3), Border's when given
    TArray<double> TileTargets;      // landform tiles' heights (Width x Height) the ground is pulled to, or empty
    double TileWeight = 0.5;
};

struct FSurface
{
    McpTerrainErosion::FGrid Grid;
    TArray<uint8> Hard;              // 1 on pads, 2 on paths, 3 on a held border: heights the result keeps exactly
    TArray<double> HardHeight;
    int32 MembraneSweeps = 0;
};

/** The membrane through the landforms with noise on top; Hard marks the pad and path cells and their heights. */
FSurface Shape(const FSpec& Spec);
/** Chamfer distance in cells from each cell of a W x H grid to the nearest nonzero one of Seeds (1e9 with none). */
TArray<double> ChamferDistance(int32 W, int32 H, const TArray<uint8>& Seeds);
/** Chamfer distance in cells from each cell to the nearest hard one. */
TArray<double> HardDistance(const FSurface& Surface);
/** Hard cells put back, the ring within BlendCells of them solved as a membrane between them and the rest, held. */
void Restore(FSurface& Surface, double BlendCells);
/** Each path's heights along it grade-limited (forward then backward, every step within MaxGrade of the last). */
TArray<double> GradeProfile(const TArray<double>& Heights, double StepCm, double MaxGrade);
/** fBm value noise in [-1, 1]: four octaves from the largest wavelength down. */
double Noise(double X, double Y, double WavelengthCells, int32 Seed);
/** Points along a polyline evenly spaced by arc length, at most a cell apart; OutStepCells is the spacing. */
TArray<FPoint2> Resample(const TArray<FPoint2>& Points, double& OutStepCells);

// audit_terrain's rules on a height grid, and what it found. A rule whose ground lies outside the grid is inconclusive.
struct FReach
{
    FPoint2 From;
    FPoint2 To;
    double MaxGrade = 0.2;
};

struct FAuditSpec
{
    TArray<FBump> Pads;              // HeightCm is the floor asked where PadHeightGiven, else the pad is judged on its mean
    TArray<bool> PadHeightGiven;
    double PadToleranceCm = 2.0;
    TArray<FLine> Paths;
    TArray<FReach> Reach;
    double WalkableDeg = 35.0;
    bool bRequireDrainage = false;
    double QuantumCm = 0.0;          // one height step of what was written: rounding may add it to any difference
    bool bTiles = false;             // the tile map judged: shapes, shared corners, each corner within TileToleranceCm
    McpTerrainTiles::FTileMap Tiles;
    double TileToleranceCm = 0.0;
};

struct FCheck
{
    bool bInside = true;
    bool bPass = false;
    double Measured = 0.0;           // pad: worst deviation (cm); path: steepest grade; reach: walked length (cells)
    double HeightCm = 0.0;           // pad: the floor judged against
    FPoint2 Worst;                   // where the measure is worst (cells)
};

struct FAudit
{
    TArray<int32> SlopeBins;         // cells by slope, 10 degrees a bin, 0 to 90
    double WalkableShare = 0.0;
    double MaxSlopeDeg = 0.0;
    int32 Undrained = 0;
    TArray<FCheck> Pads, Paths, Reach;
    FCheck Tiles;                    // Measured: the worst corner's deviation from its level (cm)
    McpTerrainTiles::FTileJudgement TileJudgement;
    int32 Failed = 0;
    int32 Inconclusive = 0;
};

/** Every rule judged on the grid; slope by central differences, reach by the shortest walk no step of which is steeper. */
FAudit Audit(const McpTerrainErosion::FGrid& Grid, const FAuditSpec& Spec);
} // namespace McpTerrainCompile

namespace McpTerrainCompiling
{
// build_environment compile_terrain and audit_terrain (McpTerrainCompileHandler.cpp, McpTerrainAuditHandler.cpp).
bool HandleCompileTerrain(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditTerrain(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpTerrainCompiling
