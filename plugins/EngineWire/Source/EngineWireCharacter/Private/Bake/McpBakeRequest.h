// Copyright (c) 2025 EngineWire Contributors
#pragma once

// bake_mesh_maps' meshes and maps: the low mesh from its render data, the high mesh in a BVH, the six maps per tile.

#include "Bake/McpBake.h"
#include "McpSpatialCore.h"

#include <atomic>

class UStaticMesh;
class UTexture2D;

namespace McpBake
{
/** The high mesh: welded positions, triangles, corner normals and slots, curvature per vertex, a BVH for rays. */
class FHigh
{
public:
	/** The high mesh welded, with its normals, curvature and BVH; with Stop set while it is built (read every 65536
	 *  vertices or triangles, at each split of the triangles into parts and after each part's BVH, which the engine
	 *  builds to its end once begun), it is left unbuilt. The BVH is built a part of at most PartTriangles at a time
	 *  (tests use fewer), OnPart told after each part with how many are built of how many. */
	FHigh(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop = nullptr, TFunction<void(int32 Built, int32 Parts)> OnPart = nullptr, int32 PartTriangles = 1 << 18);
	~FHigh();
	/** Whether it was built to its end (false: stopped, and nothing may be asked of it). */
	bool Built() const { return Tree.IsValid(); }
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
 *  linear: the colour of the high slot the ray found; empty without them); HitNormal (3, world) and Frame (9: the
 *  engine's tangent, bitangent and normal at the texel, unnormalized as its pixel shader has them) for the proof. */
struct FTileMaps
{
	FBakeImage Normal, Height, Ao, Bent, Curvature, Id, Color, HitNormal, Frame;
	int32 Texels = 0, Hits = 0;
};

/** The low mesh as rendered (its LOD 0 render data: positions, UV0 and the tangent frames the engine built). */
bool ReadLow(UStaticMesh* Mesh, FLow& Out, FString& Why);
/** Bakes one tile's maps (u in [Tile, Tile + 1), v in [0, 1]) into M; once Stop is set the rest is left unbaked. */
void BakeTile(const FLow& Low, const FHigh& High, const FOptions& Options, int32 Tile, FTileMaps& M, const std::atomic<bool>* Stop = nullptr);
/** The curvature scale (98th percentile of Abs, the baked texels' |H|) when the options leave it 0. Once Stop is set it
 *  ends within 65536 texels and answers 1 (its caller drops the bake). */
double CurvatureRange(TArrayView<const float> Abs, const std::atomic<bool>* Stop = nullptr);

/** The maps a bake writes, in texture order: Normal, AO, Curvature, BentNormal, Height, ID, and BaseColor with slot
 *  colours. */
enum class EBakeMap : uint8 { Normal, Ao, Curvature, Bent, Height, Id, Color };
constexpr int32 BakeMapCount = 7;
/** A tile's image of a map. */
const FBakeImage& MapImage(const FTileMaps& M, EBakeMap Map);
/** A map's texels as its texture source stores them (Range scales Height and Curvature: Range maps to 1); empty once
 *  Stop is set (read every 65536 texels), so no part of a block is kept. */
TArray<uint8> EncodeMap(EBakeMap Map, const FBakeImage& Image, double Range, const std::atomic<bool>* Stop = nullptr);
/** One stored texel back to linear values (C of them), inverting EncodeMap. */
void DecodeTexel(EBakeMap Map, const uint8* Bytes, double Range, float* Out);

/** A bake streamed one tile at a time: each map's encoded block per tile (bake, encode, prove, free; no decoded copy
 *  of a map is kept), and what the proof gathers on the way. */
struct FBakeStream
{
	TArray<TArray<uint8>> Blocks[BakeMapCount]; // per map, per tile; none for a map not baked
	int32 Resolution = 0, Tiles = 0;
	double HeightRange = 0.0, CurvatureScale = 0.0;
	int64 Texels = 0, Hits = 0, Decoded = 0, OverMax = 0;
	TArray<int64> AngleBins; // decoded normal error per thousandth of a degree
	double WorstAngle = 0.0, HeightError = 0.0, AoSum = 0.0;
};
/** Peak bytes of a bake: a tile's working maps, every tile's encoded blocks (and its curvature while the scale is found
 *  from the bake), a texture's source while it is written. */
int64 BakeBytes(int32 Resolution, int32 Tiles, bool bBaseColor, bool bCurvatureScaleGiven);
constexpr int64 MaxBakeBytes = int64(4) << 30;
/** What the rays' copy of the high mesh holds beside the mesh as read (both are held while it is built), a triangle: its
 *  weld table, welded positions, vertex normals and curvature (at most three vertices a triangle), its indices, slots
 *  and corner normals, and its BVH with its parts' triangle order (the centres the parts are split by, 24 bytes, are
 *  let go before the BVH is built). */
constexpr int64 HighRayBytes = 468;
/** What the low mesh as the bake reads it holds, a triangle: at most three vertices of position, UV and tangent frame,
 *  and its indices. */
constexpr int64 LowTriangleBytes = 348;
/** What repacking holds beside the low mesh as read, a triangle: its corners' positions and UVs copied out (120 bytes),
 *  the chart finder's corner keys, corner ids, edge map and union-find (at most about 430), and the charts' triangles and
 *  corner UVs (52). */
constexpr int64 RepackTriangleBytes = 600;
/** What the worker holds for the low mesh beside BakeBytes' maps, at the larger of its two stages, which do not overlap:
 *  while a tile is baked, each vertex's tangent as the engine rebuilds it and its handedness (32 bytes a vertex); while
 *  the bake is proved, its corners copied out, the chart finder's tables and the charts, as repacking holds them
 *  (RepackTriangleBytes a triangle), with a tile's texel owners (4 bytes a texel, under the tile's working maps BakeBytes
 *  counts, which are freed by then). */
inline int64 LowWorkBytes(int64 LowTriangles, int64 LowVertices) { return FMath::Max(RepackTriangleBytes * LowTriangles, 32 * LowVertices); }
/** Bakes Tiles tiles into Out, each proved from its own encoded bytes (normal and height decode, MaxNormalDegrees for
 *  the normal error) before it is freed; false once the run is stopped. */
bool BakeStream(const FLow& Low, const FHigh& High, const FOptions& Options, int32 Tiles, double MaxNormalDegrees, const std::atomic<bool>* Stop,
	TFunctionRef<void(float, const FString&)> Progress, FBakeStream& Out);

/** Whether every texture WriteTextures would write in Folder (the six maps, and BaseColor with slot colours) may be:
 *  a texture there is refilled, any other asset there refused (ASSET_EXISTS), before anything is baked or written. */
bool CheckTexturePaths(const FString& Folder, const FString& Base, bool bBaseColor, FString& Why, FString& Code);

/** The map whose texture WriteTextures would write at Package (a package path, case ignored), empty when none: the
 *  repacked low mesh is never written where the bake writes one of its maps. */
FString TextureAt(const FString& Folder, const FString& Base, bool bBaseColor, const FString& Package);

/** The maps as UDIM textures (one block per tile, blocks along a row) in Folder, named T_<Base>_<Map>, from the
 *  stream's encoded blocks, each map's blocks freed once its texture holds them. Each saved source is read back block
 *  by block; OutBad counts the textures whose blocks are missing or not the bytes encoded, and a block that cannot be
 *  read back whole is false with Why naming the texture and block. */
bool WriteTextures(FBakeStream& Stream, const FString& Folder, const FString& Base, TArray<UTexture2D*>& OutTextures, int32& OutBad, FString& Why);
} // namespace McpBake
