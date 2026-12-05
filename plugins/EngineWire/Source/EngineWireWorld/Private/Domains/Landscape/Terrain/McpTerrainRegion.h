// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Landscape/Terrain/McpTerrainCompile.h"

class ALandscape;
class ULandscapeInfo;

// The landscape side of compile_terrain and audit_terrain: a region of a landscape's vertices read as a height grid in
// cm and written back as one undo step, and the landforms and rules of a payload, given in world cm, put in its cells.
namespace McpTerrainCompiling
{
struct FTerrainRegion
{
    ALandscape* Landscape = nullptr;
    ULandscapeInfo* Info = nullptr;
    int32 MinX = 0, MinY = 0, MaxX = 0, MaxY = 0;
    int32 W = 0, H = 0;
    FVector Scale = FVector::OneVector;
    bool bWhole = true;              // the region is the landscape's whole extent

    /** A world point in the region's cells (X, Y) and its height in the grid's cm. */
    McpTerrainCompile::FPoint2 ToCell(const FVector& World) const;
    double ToCm(const FVector& World) const;
    FVector ToWorld(double X, double Y, double Cm) const;
    /** One written height step, cm. */
    double QuantumCm() const { return Scale.Z / 128.0; }
};

/** The payload's landscape and region; replies and returns false when there is none, or it is over MaxCells. */
bool ResolveRegion(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                   FTerrainRegion& Out);
/** The heights of the edit layer an edit writes (sculpt's), in cm. */
McpTerrainErosion::FGrid ReadGrid(const FTerrainRegion& Region);
/** Heights rounded to what a landscape stores; Heights is left as the rounded values in cm. Returns the raw samples. */
TArray<uint16> Quantize(const FTerrainRegion& Region, TArray<double>& Heights);
/** The raw samples written to that layer as one undo step, merged before it returns; its undo block goes into Result. */
void WriteRaw(const FTerrainRegion& Region, const TArray<uint16>& Raw, const TCHAR* Title, const TSharedPtr<FJsonObject>& Result);

/** pads [{location {x, y, z?}, radiusCm}]; a pad with no z keeps the ground's height at its centre (Ground). */
bool ReadPads(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, const McpTerrainErosion::FGrid* Ground,
              TArray<McpTerrainCompile::FBump>& Out, TArray<bool>& OutGiven, FString& OutError);
/** Field [{points [{x, y}...], z (bNeedZ), widthCm, maxGrade}] as lines in cells. */
bool ReadLines(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, const FTerrainRegion& Region, bool bNeedZ, double DefaultWidthCm,
               TArray<McpTerrainCompile::FLine>& Out, FString& OutError);
/** peaks [{location {x, y, z}, radiusCm}]. */
bool ReadPeaks(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, TArray<McpTerrainCompile::FBump>& Out, FString& OutError);
/** tiles {levelsZ | levels, levelStepCm, baseZ; tileCm, shapes, levelWeights, pins [{location, level}], borderLevel, seed,
    maxBacktracks, weight} (McpTerrainTilesJson.cpp); bAsked false without tiles. */
bool ReadTiles(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, McpTerrainTiles::FTileSpec& Out, bool& bAsked, FString& OutError);
/** The laid tiles as a reply in world cm, and read back for an audit. */
TSharedPtr<FJsonObject> TileMapToJson(const McpTerrainTiles::FTileMap& Map, const FTerrainRegion& Region);
bool ReadTileMap(const TSharedPtr<FJsonObject>& Json, const FTerrainRegion& Region, McpTerrainTiles::FTileMap& Out, FString& OutError);
/** tileToleranceCm, else a quarter of the map's smallest level step (100 cm with one level). */
double TileTolerance(const TSharedPtr<FJsonObject>& Payload, const McpTerrainTiles::FTileMap& Map);
/** The audit as a reply: slopes, drainage, each rule's measure and where, and the verdict. */
TSharedPtr<FJsonObject> AuditJson(const McpTerrainCompile::FAudit& Audit, const McpTerrainCompile::FAuditSpec& Spec, const FTerrainRegion& Region);
/** pass, fail, or inconclusive (no rule failed, but one could not be judged, or none was given). */
FString Verdict(const McpTerrainCompile::FAudit& Audit, const McpTerrainCompile::FAuditSpec& Spec);
} // namespace McpTerrainCompiling
