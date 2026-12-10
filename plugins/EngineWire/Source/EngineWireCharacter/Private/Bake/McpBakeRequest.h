// Copyright (c) 2025 EngineWire Contributors
#pragma once

// bake_mesh_maps' meshes and maps: the low mesh from its render data, the high mesh in a BVH, the six maps per tile.

#include "Bake/McpBake.h"
#include "McpSpatialCore.h"

class UStaticMesh;
class UTexture2D;

namespace McpBake
{
/** The high mesh: welded positions, triangles, corner normals and slots, curvature per vertex, a BVH for rays. */
class FHigh
{
public:
	FHigh(const McpSpatial::FMesh& Mesh);
	~FHigh();
	/** The first hit along Origin + t Dir for t in (0, MaxT]: the triangle and barycentrics, or false. */
	bool Hit(const FVector3d& Origin, const FVector3d& Dir, double MaxT, double& OutT, int32& OutTri, FVector3d& OutBary) const;
	/** The surface nearest P on the line P + h N, h in [-Rear, Front]: OutHeight is that h (out along N positive). */
	bool NearestAlong(const FVector3d& P, const FVector3d& N, double Front, double Rear, double& OutHeight, int32& OutTri, FVector3d& OutBary) const;
	FVector3d Normal(int32 Tri, const FVector3d& Bary) const;
	double Curvature(int32 Tri, const FVector3d& Bary) const;
	int32 Group(int32 Tri) const { return Groups.IsValidIndex(Tri) ? Groups[Tri] : 0; }
	FVector3d Point(int32 Tri, const FVector3d& Bary) const;
	TArray<FVector3d> Positions;
	TArray<int32> Indices;
	TArray<FVector3d> CornerNormals;
	TArray<int32> Groups;
	TArray<double> VertexCurvature;
	FBox3d Bounds;

private:
	struct FTree;
	TUniquePtr<FTree> Tree;
};

struct FOptions
{
	int32 Resolution = 512;
	double Front = 0.0, Rear = 0.0; // cage distances out and in along the low normal, cm
	int32 AoRays = 16;
	double AoDistance = 0.0;
	int32 Padding = 4;
	double CurvatureScale = 0.0; // |H| that maps to full curvature (0: the 98th percentile)
	TArray<FLinearColor> SlotColors; // linear colour per high slot: when given, the BaseColor map is baked too
};

/** One tile's maps, linear floats, before quantization: Normal (3, tangent space), Height (1, cm signed), AO (1),
 *  BentNormal (3, tangent space), Curvature (1, 1/cm signed), ID (3, linear colour), with slot colours BaseColor (3,
 *  linear: the colour of the high slot the ray found; empty without them); HitNormal (3, world) for the proof. */
struct FTileMaps
{
	FBakeImage Normal, Height, Ao, Bent, Curvature, Id, Color, HitNormal, Frame;
	int32 Texels = 0, Hits = 0;
};

/** The low mesh as rendered (its LOD 0 render data: positions, UV0 and the tangent frames the engine built). */
bool ReadLow(UStaticMesh* Mesh, FLow& Out, FString& Why);
/** Bakes every tile's maps; Tiles from the UVs (u in [t, t + 1), v in [0, 1]). */
TArray<FTileMaps> BakeTiles(const FLow& Low, const FHigh& High, const FOptions& Options, int32 Tiles);
/** The curvature scale (98th percentile |H| over the baked texels) when the options leave it 0. */
double CurvatureRange(const TArray<FTileMaps>& Maps);

/** Whether every texture WriteTextures would write in Folder (the six maps, and BaseColor with slot colours) may be:
 *  a texture there is refilled, any other asset there refused (ASSET_EXISTS), before anything is baked or written. */
bool CheckTexturePaths(const FString& Folder, const FString& Base, bool bBaseColor, FString& Why, FString& Code);

/** The six maps as UDIM textures (one block per tile, blocks along a row) in Folder, named T_<Base>_<Map>. Stored
 *  values come back in OutStored (per map, per tile, linear) as read from the saved sources. */
bool WriteTextures(const TArray<FTileMaps>& Maps, const FString& Folder, const FString& Base, double HeightRange, double CurvatureScale, TArray<UTexture2D*>& OutTextures,
	TArray<TArray<FBakeImage>>& OutStored, FString& Why);
} // namespace McpBake
