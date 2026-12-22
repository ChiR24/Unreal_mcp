// Copyright (c) 2025 EngineWire Contributors
#pragma once

// High-to-low map baking, six maps over UDIM tiles at one texel density:
// - Texel equalization: the low mesh's UV charts (triangles joined across edges whose two ends keep their UVs) are each
//   scaled by sqrt(surface area / UV area), so every chart gets the same texels per cm; each turns to its smallest
//   bounding rectangle (rotating calipers on its UV hull, Freeman and Shapira 1975), and the charts' own shapes are
//   packed onto a row of UDIM tiles (1001, 1002, ...) by the Tetris-like horizon packing of Levy et al. 2002 (biggest
//   first, four quarter turns, dropped where they leave the least area under them), at the largest common scale that
//   fits (bisected). Charts keep a gutter of twice the padding between them, so dilation never bleeds one into another
//   and the default padding (resolution / 128) keeps them apart down to the 128-texel mip.
// - Tangent space: the low mesh's tangent frames are the ones the engine built for it (MikkTSpace, read from its render
//   data), so the normal map decodes in the same basis the shader uses.
// - Rays: from each texel's point on the low, the high mesh's surface nearest it along the normal line (two rays from
//   the point over a BVH of the high's triangles: front distance out, rear distance in). The first hit of one ray from
//   the cage would let a bump beside a crease, which the cage passes over, cover the crease.
// - Maps: Normal (the high's interpolated normal in the low's tangent frame), Height (the signed distance from low to
//   high along the normal), AO and BentNormal (cosine-weighted hemisphere rays from the hit, stratified and turned per
//   texel; the mean open direction in tangent space), Curvature (the high's mean curvature by the cotangent Laplacian,
//   Meyer et al. 2003, signed by the normal), ID (the high's material slot as a colour).
// - Dilation: texels outside every chart take their filled neighbours' mean, padding rings out (ID: the first
//   neighbour's colour, never a blend). Past the padding every texel takes the value of the nearest filled one (the
//   exact Euclidean feature transform, Felzenszwalb and Huttenlocher 2012), so the smaller mips, which average the
//   gutters into the charts, never blend empty black into a chart's edge.

#include "CoreMinimal.h"

#include <atomic>

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpBake
{
/** The low mesh as the engine renders it: render vertices with their tangent frames, triangles, UV0. */
struct FLow
{
	TArray<FVector3d> Positions;
	TArray<FVector2d> Uvs;
	TArray<FVector3d> TangentX, TangentY, TangentZ;
	TArray<int32> Indices;
	int32 NumTriangles() const { return Indices.Num() / 3; }
};

/** P turned by Angle (radians) about the origin. */
inline FVector2d Turn(const FVector2d& P, double Angle)
{
	const double C = FMath::Cos(Angle), S = FMath::Sin(Angle);
	return FVector2d(C * P.X - S * P.Y, S * P.X + C * P.Y);
}

/** A UV chart: its triangles, surface and UV areas, and where packing put it. */
struct FChart
{
	TArray<int32> Triangles;
	double SurfaceArea = 0.0;
	double UvArea = 0.0;
	/** Its corner UVs as found, three per triangle. */
	TArray<FVector2d> Points;
	/** The rotation (radians) to its smallest rectangle and that rectangle's lower corner and size (before scaling). */
	double Angle0 = 0.0;
	/** Packing: the rotation it was packed at (Angle0 plus quarter turns), its turned lower corner (before scaling),
	 *  the tile and its place on the tile. */
	double Angle = 0.0;
	FVector2d RectMin = FVector2d::ZeroVector;
	FVector2d RectSize = FVector2d::ZeroVector;
	int32 Tile = 0;
	FVector2d Offset = FVector2d::ZeroVector;
};

/** Charts of triangles over corner UVs Uv (3 per triangle) and corner positions Pos (3 per triangle). Once Stop is set
 *  it ends at its next check (every 65536 corners or triangles, inside each chart too, and in MinAreaRect) with no
 *  chart: the caller drops it. */
TArray<FChart> FindCharts(TArrayView<const FVector3d> Pos, TArrayView<const FVector2d> Uv, const std::atomic<bool>* Stop = nullptr);
/** The angle that turns Points (a chart's UVs) to their smallest-area bounding rectangle, and that rectangle. Once Stop
 *  is set it ends at its next check (every 65536 steps of sorting the points, of building their hull and of trying its
 *  sides) with 0, which the caller drops. */
double MinAreaRect(TArrayView<const FVector2d> Points, FVector2d& OutMin, FVector2d& OutSize, const std::atomic<bool>* Stop = nullptr);
#if WITH_DEV_AUTOMATION_TESTS
/** Tests only: called at each stop check of FindCharts and MinAreaRect, just before it reads Stop, with the phase it is
 *  in: "corners", "edges", "charts", "points" (FindCharts), "sort", "hull" or "sides" (MinAreaRect). Each thread has its
 *  own, so a bake worker running meanwhile never calls the one a test set. */
inline thread_local TFunction<void(const TCHAR* Phase)> AtChartCheck;
#endif
/** Packs the charts' shapes (each density-scaled by Scale) onto at most Tiles unit tiles of Cells x Cells cells, with
 *  Margin (UV) clear round each; false when they do not fit. */
bool Pack(TArray<FChart>& Charts, double Scale, int32 Tiles, double Margin, int32 Cells);
/** The largest common scale (UV per cm) that packs onto Tiles, by bisection; 0 when none does. */
double FitScale(TArray<FChart>& Charts, int32 Tiles, double Margin, int32 Cells);
/** The packed UV of a corner of a chart: rotated, density-scaled, moved to its tile. */
FVector2d PackedUv(const FChart& Chart, double Scale, const FVector2d& Uv);
/** Texels per cm of each triangle (sqrt of UV area times Resolution^2 over surface area), and their area-weighted
 *  coefficient of variation. */
double DensityCv(TArrayView<const FVector3d> Pos, TArrayView<const FVector2d> Uv, double Resolution, double* OutMean = nullptr);

/** A row-major map of a tile, W x H texels of C channels, and which texels a chart covers. */
struct FBakeImage
{
	int32 W = 0, H = 0, C = 1;
	TArray<float> Data;
	TArray<uint8> Filled;
	void Init(int32 InW, int32 InH, int32 InC)
	{
		W = InW;
		H = InH;
		C = InC;
		Data.Init(0.0f, W * H * C);
		Filled.Init(0, W * H);
	}
	float* At(int32 X, int32 Y) { return &Data[(Y * W + X) * C]; }
};
/** Calls Texel(x, y, barycentrics) for each texel of an R x R tile whose centre lies in the triangle A, B, C (in
 *  texels; texel row y at v = (y + 0.5) / R). Once Stop is set it ends at the next row. */
void Rasterize(const FVector2d& A, const FVector2d& B, const FVector2d& C, int32 R, TFunctionRef<void(int32, int32, const FVector3d&)> Texel, const std::atomic<bool>* Stop = nullptr);
/** Rings rings of dilation: an empty texel next to filled ones takes their mean (bNearest: the first one's value).
 *  Once Stop is set it ends at the next row it scans or fills, the image part dilated (its caller drops it). */
void Dilate(FBakeImage& Image, int32 Rings, bool bNearest, const std::atomic<bool>* Stop = nullptr);

/** For every texel, the index of the nearest filled one (exact Euclidean feature transform), or INDEX_NONE when none is.
 *  Once Stop is set it ends at the next column or row, the transform part done (its caller drops the tile). */
TArray<int32> NearestFilled(const FBakeImage& Image, const std::atomic<bool>* Stop = nullptr);
/** Every empty texel takes the value of the filled texel Nearest names; the filled flags stay. Once Stop is set it ends
 *  at the next row, the image part filled (its caller drops the tile). */
void FillEmpty(FBakeImage& Image, TArrayView<const int32> Nearest, const std::atomic<bool>* Stop = nullptr);

/** Mean curvature per vertex of a welded triangle mesh by the cotangent Laplacian over mixed Voronoi areas, positive
 *  where the surface bulges along Normals; empty once Stop is set (read every 65536 triangles). */
TArray<double> MeanCurvature(TArrayView<const FVector3d> Positions, TArrayView<const int32> Indices, TArrayView<const FVector3d> Normals, const std::atomic<bool>* Stop = nullptr);

/** The i-th of N stratified cosine-weighted directions about +Z (Hammersley points), turned by Rotation radians. */
FVector3d CosineDirection(int32 I, int32 N, double Rotation);

/** A distinct colour per material slot (golden-ratio hues), linear. */
FLinearColor IdColor(int32 Slot);

bool HandleBakeMeshMaps(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpBake
