// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A biome as rules, the part of compile_biome and verify_biome that never touches the engine: species that grow only on
// their own slope and height, at their own spacing, never on a road's verge nor across a line that must stay in view.
// The solve is multi-class dart throwing (Wei 2010, "Multi-class blue noise sampling"): each dart goes to the species
// least filled so far, and a dart that meets only instances of smaller, better-filled species takes their place, so the
// classes fill together rather than the first leaving the rest its gaps. A dart is kept only where every rule holds, so
// the layout meets the rules by construction, and a density the rules cannot hold comes back short with the rule that
// turned most of its darts away (stoppedBy), never packed past it.
namespace McpBiome
{
struct FSpecies
{
    FString Name;
    FString MeshPath;
    double DensityPerHa = 100.0;    // wanted instances per hectare of the ground this species may grow on
    double SpacingCm = 300.0;       // nearest one of the same species, trunk to trunk
    double RadiusCm = 50.0;         // its footprint at scale 1: no other instance's footprint overlaps it
    FVector2D SlopeDeg = FVector2D(0.0, 90.0);
    FVector2D HeightCm = FVector2D(-1e9, 1e9);
    FVector2D Scale = FVector2D(1.0, 1.0);
    bool bAlignToNormal = false;
    double Clumping = 0.0;          // 0 even; 1 grows only where its clump field is high
    double ClumpSizeCm = 2000.0;
    double SightRadiusCm = 50.0;    // the farthest its mesh bounds reach from the pivot in plan, for sightlines
    double BottomCm = 0.0;          // the mesh's lowest and highest point over its pivot at scale 1, for sightlines
    double TopCm = 100.0;
};

/** Ground read on a grid: Z and the up-facing normal at each sample, Valid where a ground surface was found. */
struct FGround
{
    FVector2D Origin = FVector2D::ZeroVector;  // sample (0, 0)
    double Cell = 100.0;
    int32 Width = 0;
    int32 Height = 0;
    TArray<double> Z;
    TArray<FVector> Normal;
    TArray<uint8> Valid;

    bool Sample(const FVector2D& At, double& OutZ, FVector& OutNormal) const;
    /** The flattest and steepest ground At may stand on, in degrees: the cell's four corner normals and the four
     *  triangles its corners make either way across. A blended normal smooths a lip a face of the cell is steep on. */
    FVector2D SlopeRange(const FVector2D& At) const;
    double SampleAreaCm2() const { return Cell * Cell; }
};

struct FRoad
{
    TArray<FVector> Points;     // a polyline along the road's centre
    double ClearanceCm = 300.0; // nothing's footprint comes nearer than this to the centre line
};

struct FSightline
{
    FVector From = FVector::ZeroVector;
    FVector To = FVector::ZeroVector;
    double RadiusCm = 50.0;     // the line's own thickness: an instance's footprint within it, at the line's height, blocks
};

struct FInstance
{
    int32 Species = 0;
    FVector Location = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    double Scale = 1.0;
};

enum class EStop : uint8
{
    Reached,    // the wanted density was placed
    Room,       // the darts ran out of room: the spacing, footprints, roads or sightlines leave no more
    NoGround,   // no ground meets its slope and height
    Budget,     // the instance cap or the deadline came first
};

// What turned a species' darts away: its own clumping, the ground under the dart, a road's verge, a sightline, or
// another instance's spacing or footprint.
enum class ERule : uint8
{
    Clumping,
    Ground,
    Roads,
    Sightlines,
    Spacing,
    Count
};

struct FSpeciesResult
{
    int32 Wanted = 0;
    int32 Placed = 0;
    double SuitableHa = 0.0;
    EStop Stop = EStop::Reached;
    int32 Rejected[static_cast<int32>(ERule::Count)] = {};
    int32 Evicted = 0; // its instances a larger, less-filled species' dart took the place of
    int32 OffGround = 0; // solved, then dropped: the level's own ground under it broke a rule the samples held
    /** The rule that turned most of its darts away (with Room), else none. */
    const TCHAR* StoppedBy() const;
};

struct FRequest
{
    FGround Ground;
    TArray<FSpecies> Species;
    TArray<FRoad> Roads;
    TArray<FSightline> Sightlines;
    int32 Seed = 0;
    int32 MaxInstances = 20000;
    double Deadline = TNumericLimits<double>::Max();  // FPlatformTime::Seconds
};

struct FResult
{
    TArray<FInstance> Instances;
    TArray<FSpeciesResult> Species;
};

FResult Solve(const FRequest& Request);

/** Slope of an up-facing normal, degrees from flat. */
double SlopeDeg(const FVector& Normal);
/** Horizontal distance from a point to a polyline. */
double DistanceToPolyline2D(const FVector2D& At, const TArray<FVector>& Points);
/** Whether an instance (footprint Radius, from Bottom to Top over Location) stands in the sightline's way. */
bool BlocksSightline(const FSightline& Line, const FVector& Location, double RadiusCm, double BottomCm, double TopCm);
/** The least distance between the segment Start-End and the box (0 when they meet). */
double SegmentToBoxDistance(const FBox& Box, const FVector& Start, const FVector& End);
/** A smooth field in [0, 1] (value noise, one octave), the same for the same seed. */
double ClumpField(const FVector2D& At, double SizeCm, int32 Seed);
const TCHAR* StopName(EStop Stop);
} // namespace McpBiome
