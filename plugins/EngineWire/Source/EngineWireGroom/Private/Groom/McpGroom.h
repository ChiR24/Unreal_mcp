// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
struct FMeshDescription;

// Grooms (animation_physics verify_groom, make_groom, bind_groom). A groom is groups of strands, each a polyline of
// points with a width, rooted on a mesh it is bound to. The checks read the strands as the asset holds them and,
// given the mesh, where they sit on it: roots off the surface float, strands under it are buried. The generator grows
// strands on a mesh (or one material slot of it) and its output passes those checks.
namespace McpGroom
{
// A triangle surface (a mesh's LOD 0, in its own space) with a uniform grid for closest-point queries.
class FSurface
{
public:
	// The triangles of Mesh, only those of the material slot Slot when it is set. False when none are left.
	bool Build(const FMeshDescription& Mesh, FName Slot = NAME_None);
	bool Build(TArray<FVector3f> Points, TArray<int32> Indices);

	// A point picked uniformly by area from Random in [0,1)^3, and the surface normal there.
	void Sample(const FVector3f& Random, FVector3f& OutPoint, FVector3f& OutNormal) const;

	// The signed distance from Point to the surface (negative behind it, by the closest triangle's normal), with that
	// closest point and normal when asked.
	double Nearest(const FVector3f& Point, FVector3f* OutClosest = nullptr, FVector3f* OutNormal = nullptr) const;

	int32 NumTriangles() const { return Indices.Num() / 3; }
	double Area() const { return TotalArea; }

private:
	TArray<FVector3f> Points;
	TArray<int32> Indices;
	TArray<FVector3f> Normals;
	TArray<double> CumulativeArea;
	double TotalArea = 0.0;
	FBox3f Bounds;
	FIntVector Cells;
	FVector3f CellSize;
	TArray<TArray<int32>> Grid;  // the triangles overlapping each cell

	int32 CellIndex(const FIntVector& Cell) const { return (Cell.Z * Cells.Y + Cell.Y) * Cells.X + Cell.X; }
	FIntVector CellOf(const FVector3f& Point) const;
	double TriangleDistance(int32 Triangle, const FVector3f& Point, FVector3f& OutClosest) const;
};

// Strands: points, how many each strand has, and each point's radius (cm).
struct FStrands
{
	TArray<FVector3f> Points;
	TArray<int32> Counts;
	TArray<float> Radius;

	int32 Num() const { return Counts.Num(); }
};

// How make_groom grows strands.
struct FGrowth
{
	int32 Strands = 2000;
	int32 PointsPerStrand = 8;
	double LengthCm = 15.0;
	double LengthJitter = 0.2;   // each strand's length varies by up to this share
	double Droop = 0.5;          // 0 grows along the surface normal, 1 bends fully down by the tip
	double CurlRadiusCm = 0.0;
	double CurlTurns = 0.0;
	double RootWidthMm = 0.08;
	double TipWidthMm = 0.02;
	int32 Seed = 1;
};

// Strands rooted on Roots and, when Body is set, kept out of it: a point that would sink into the body is lifted back
// onto its surface (a strand drooping over a head lies on it).
FStrands Grow(const FSurface& Roots, const FSurface* Body, const FGrowth& Growth);

// One group as the asset holds it.
struct FGroup
{
	FString Name;
	FStrands Strands;
	int32 Guides = 0; // built simulation curves, after Unreal's decimation
	const TCHAR* GuideSource = TEXT("generated");
	bool bSimulate = false;
	bool bMissingImportedGuides = false;
};

struct FLimits
{
	double RootGapCm = 1.0;      // a root further than this from the surface floats
	double BuriedShare = 0.1;    // more than this share of a group's strands ending under the surface is a problem
	double MinLengthCm = 0.1;
	double KinkDeg = 120.0;      // a turn sharper than this between segments is a kink
};

// Problems: empty_group, degenerate_strands, zero_width, floating_roots, buried_strands, missing_guides. Notes:
// kinked_strands, coarse_strands, no_surface. One row per group.
TSharedPtr<FJsonObject> Verify(const TArray<FGroup>& Groups, const FSurface* Surface, const FLimits& Limits);

bool HandleVerifyGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBindGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpGroom
