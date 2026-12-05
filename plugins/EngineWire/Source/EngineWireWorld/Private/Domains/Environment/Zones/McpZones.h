// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// Zoning by wave function collapse (the plan's E3 for foliage zoning and wear placement): a grid of cells over an area,
// each given one zone so that every cell meets its zone's ground conditions (slope, height, clearance) and no two cells
// side by side hold zones the rules keep apart. It is the same solver as assemble_modules (McpModuleKit::Solve:
// minimum-entropy collapse, propagation, a trail, bounded backtracking, fresh seeds), its sockets labels read from rules
// instead of mesh faces. Cells off the ground hold no zone. Check judges a map on its own, from cells read again.
namespace McpZones
{
struct FZone
{
    FString Name;
    double Weight = 1.0;
    double MinSlopeDeg = 0.0, MaxSlopeDeg = 90.0;
    double MinHeightCm = -1.0e12, MaxHeightCm = 1.0e12;
    double MinClearanceCm = 0.0;
};

struct FZoneSpec
{
    TArray<FZone> Zones;
    TArray<FIntPoint> Apart;       // zone pairs that may not be side by side (a zone may be kept from itself)
    double CellCm = 400.0;
    int32 Seed = 1;
    int32 MaxBacktracks = 2000;
    int32 Attempts = 5;
};

// What a zone cell stands on, measured at its centre.
struct FZoneCell
{
    bool bGround = false;
    double SlopeDeg = 0.0, HeightCm = 0.0, ClearanceCm = 0.0;
};

struct FZoneMap
{
    FVector2D Origin = FVector2D::ZeroVector;   // the first cell's centre
    double Cell = 400.0;
    int32 Width = 0, Height = 0;
    TArray<int32> Zone;                         // per cell, X fastest; INDEX_NONE off the ground
    bool bSolved = false;
    int32 Backtracks = 0;
    FString Why;

    /** The zone at At, INDEX_NONE off the map or off the ground. */
    int32 At(const FVector2D& Point) const;
};

/** Whether a zone's conditions hold on a cell. */
bool Suits(const FZone& Zone, const FZoneCell& Cell);

/** The zones laid over Cells (Width x Height, X fastest) by the collapse, before Deadline (FPlatformTime::Seconds()). */
FZoneMap Solve(const FZoneSpec& Spec, const TArray<FZoneCell>& Cells, int32 Width, int32 Height, double Deadline);
/** The same collapse over cells whose allowed zones are given: bit i allows zone i, bit 63 an empty cell (no zone). A
    cell with no bit set makes the map unsolvable. */
FZoneMap SolveAllowed(const FZoneSpec& Spec, const TArray<uint64>& Allowed, int32 Width, int32 Height, double Deadline);

struct FZoneIssues
{
    TArray<int32> Unsuited;        // cells whose zone's conditions do not hold, or ground left without a zone
    TArray<FIntPoint> Touching;    // cell pairs side by side holding zones kept apart, each pair once
    bool IsClean() const { return Unsuited.Num() == 0 && Touching.Num() == 0; }
};

/** A map judged against the rules on Cells read again (the map's own grid). */
FZoneIssues Check(const FZoneSpec& Spec, const FZoneMap& Map, const TArray<FZoneCell>& Cells);

/** The zones asked: { cellCm, seed, maxBacktracks, zones: [{name, weight, slopeDeg {min,max}, heightCm {min,max},
    minClearanceCm}], apart: [[a, b]] }. False with why at the first unusable field. */
bool ReadSpec(const TSharedPtr<FJsonObject>& Json, FZoneSpec& Out, FString& OutWhy);
/** Index of a zone by name, INDEX_NONE when none has it. */
int32 Find(const FZoneSpec& Spec, const FString& Name);

/** The map as a reply object { originCm, cellCm, width, height, zones (names), cells (zone index per cell, -1 none),
    counts }; ReadMap reads one back for an audit. */
TSharedPtr<FJsonObject> MapToJson(const FZoneSpec& Spec, const FZoneMap& Map);
bool ReadMap(const TSharedPtr<FJsonObject>& Json, const FZoneSpec& Spec, FZoneMap& Out, FString& OutWhy);
} // namespace McpZones
