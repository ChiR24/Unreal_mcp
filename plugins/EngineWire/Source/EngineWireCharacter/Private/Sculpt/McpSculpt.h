// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Voxel sculpting, the high-poly half of a sculpt-and-bake pipeline:
// - Solidification: a source mesh (closed or not, a soup of parts) becomes a signed distance field on a voxel grid, its
//   sign from the generalized winding number (Jacobson et al. 2013, by the fast winding numbers of Barill et al. 2018,
//   inside where w >= 1/2) and its size from the distance to the nearest triangle, clamped to a narrow band.
// - Strokes: capsule chains of varying radius added (smooth union) or carved (smooth subtraction) into the field with
//   Quilez's polynomial smooth min of blend k, or inflated (the field lowered under a smooth falloff).
// - Extraction: the zero set of the field's piecewise-linear interpolant over the Kuhn (Freudenthal) split of each
//   voxel into six tetrahedra along its main diagonal. Every voxel splits its faces along the same diagonals, so the
//   tetrahedra meet face to face across the grid and the zero set is a closed 2-manifold whenever no node is exactly
//   zero (each node is nudged off zero) and the grid's border is outside (it is padded and held positive). Marching
//   cubes' ambiguous faces, which can tear a surface, do not arise.
// - Smoothing: Taubin's lambda|mu filter (1995), a positive step lambda then a negative mu with 1/lambda + 1/mu = kPB
//   the pass band, on the umbrella Laplacian: low frequencies pass and the shape does not shrink as Laplacian
//   smoothing does. The same number of plain Laplacian steps runs on a copy, so the answer shows what was kept. Across
//   a gap thinner than a voxel the two sheets can be smoothed through each other: there the vertices go back to the
//   extraction's positions (UncrossSmoothing), so the surface stays free of crossing faces.

#include "CoreMinimal.h"
#include "McpSpatialCore.h"

#include <atomic>

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpSculpt
{
/** A field sampled at the nodes Origin + (i, j, k) Voxel; negative inside. */
struct FGrid
{
	FVector3d Origin = FVector3d::ZeroVector;
	double Voxel = 1.0;
	FIntVector Dims = FIntVector(0, 0, 0);
	TArray<float> Phi;
	int64 Index(int32 I, int32 J, int32 K) const { return (int64(K) * Dims.Y + J) * Dims.X + I; }
	FVector3d Node(int32 I, int32 J, int32 K) const { return Origin + FVector3d(I, J, K) * Voxel; }
	/** The trilinear interpolant at P (the border's value outside the grid). */
	double Sample(const FVector3d& P) const;
	/** Covers Box grown by Pad voxels, at Voxel, every node at Value. */
	void Init(const FBox3d& Box, double InVoxel, int32 Pad, float Value);
	/** The nodes per axis Init allocates for Box, Voxel and Pad. */
	static FIntVector DimsFor(const FBox3d& Box, double Voxel, int32 Pad);
};

/** A stroke: a chain of points with a radius each, or an egg or a box about one point, added, carved or inflated with blend
 *  Blend (cm), or painted: the surface inside it takes its material and the shape is left as it is. */
struct FStroke
{
	enum class EOp : uint8 { Add, Carve, Inflate, Paint };
	enum class EForm : uint8 { Chain, Egg, Box };
	EOp Op = EOp::Add;
	EForm Form = EForm::Chain;
	TArray<FVector3d> Points;
	TArray<double> Radii; // an egg's or a box's one: half its smallest side
	double Blend = 0.0;
	/** Egg, box: half its size along its own axes, and how it is turned; Round: the radius of a box's edges. */
	FVector3d Half = FVector3d::ZeroVector;
	FQuat4d Turn = FQuat4d::Identity;
	double Round = 0.0;
	/** Inflate: how far the surface moves out at the chain (in at a negative amount), falling to 0 at its radius. */
	double Amount = 0.0;
	/** Its signed distance at P: a chain's to the nearest segment, less its radius there (exact for one radius); a box's, exact;
	 *  an egg's by Quilez's estimate, exact on its surface. */
	double Distance(const FVector3d& P) const;
	FBox3d Bounds() const;
};

/** Quilez's polynomial smooth minimum of blend K (the plain min at K = 0); SmoothMax(a, b) = -SmoothMin(-a, -b). */
double SmoothMin(double A, double B, double K);

/** The most grid nodes Solidify holds positions and winding numbers for at once (32 bytes each). */
inline constexpr int64 SolidifyBatchNodes = 1 << 20;

/** The source's signed distance at each node: winding number for the sign, nearest triangle for the size, clamped to
 *  Band, a batch of whole slabs (at most SolidifyBatchNodes nodes, or one slab) at a time. Returns the nodes the winding
 *  number put inside. Once Stop is set the rest of the nodes are left as they are, from the next node or batch on. */
int64 Solidify(const McpSpatial::FMesh& Source, double Band, FGrid& Grid, const std::atomic<bool>* Stop = nullptr);
/** Applies a stroke to the nodes within its reach; once Stop is set the rest are left as they are, from the next row of
 *  nodes on (the caller drops a stroke cut short). */
void ApplyStroke(const FStroke& Stroke, double Band, FGrid& Grid, const std::atomic<bool>* Stop = nullptr);

/** The zero set of Grid by Kuhn tetrahedra: positions, outward counter-clockwise triangles. */
McpSpatial::FMesh Extract(FGrid& Grid);
/** The same, the triangles counted before the mesh grows and asked for (Admit, false to refuse: the mesh is then left
 *  empty); once Stop is set it ends at the next slab, also empty. */
McpSpatial::FMesh Extract(FGrid& Grid, TFunctionRef<bool(int64 Triangles)> Admit, const std::atomic<bool>* Stop = nullptr);

/** The most a sculpt holds for each triangle of its surface, from its extraction to its answer (vertices counted at
 *  one a triangle, the most a closed surface has): the vertex and index arrays with their growth, the edge map while
 *  extracting, the rings, the smoothing's three position copies, the comparison mesh, the welded topology and crossing
 *  check, the winding tree of the proof (about 400 bytes a triangle: each triangle's corners, centroid and normal, and
 *  its share of the expansion nodes), the material groups and seven corner values in doubles. */
inline constexpr int64 SurfaceTriangleBytes = 600;
/** What a winding-number tree over a mesh holds, a triangle. */
inline constexpr int64 WindingTreeBytes = 400;
/** The most triangles a sculpt's surface may have: past it the extraction is refused (SURFACE_TOO_LARGE). */
inline constexpr int64 MaxSculptTriangles = 8000000;

/** The vertex-to-vertex rings of a triangle mesh; none once Stop is set (checked every 65536 triangles). */
TArray<TArray<int32>> Rings(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop = nullptr);
/** Iterations of Taubin lambda|mu smoothing (Mu = 0: plain Laplacian steps of Lambda); stops between steps once Stop is set. */
void Smooth(TArray<FVector3d>& Positions, const TArray<TArray<int32>>& Rings, int32 Iterations, double Lambda, double Mu, const std::atomic<bool>* Stop = nullptr);
/** Puts back where Extracted had them the vertices of every pair of faces the smoothing made cross (with their rings),
 *  round after round until none crosses: the extraction itself never crosses, each tetrahedron's piece staying inside
 *  it, so this ends at worst there; once Stop is set no further round starts. Returns the vertices put back. */
int32 UncrossSmoothing(McpSpatial::FMesh& Mesh, const TArray<FVector3d>& Extracted, const TArray<TArray<int32>>& Rings, double WeldTolerance, const std::atomic<bool>* Stop = nullptr);
/** Mu for a pass band: 1/lambda + 1/mu = kPB. */
inline double TaubinMu(double Lambda, double PassBand) { return 1.0 / (PassBand - 1.0 / Lambda); }
/** What one lambda|mu step multiplies the highest frequency by, |(1 - 2 lambda)(1 - 2 mu)|: the umbrella Laplacian's
 *  frequencies k lie in [0, 2], and the step's gain (1 - lambda k)(1 - mu k) falls from 1 at the pass band to its value
 *  at 2, so above the pass band nothing grows exactly when this is at most 1. Over 1 the finest wrinkles grow every
 *  step until the surface comes apart. (Inside the pass band the gain tops 1 a little by design: that is what keeps
 *  Taubin's filter from shrinking the shape.) */
inline double TaubinHighGain(double Lambda, double Mu) { return FMath::Abs((1.0 - 2.0 * Lambda) * (1.0 - 2.0 * Mu)); }
/** The most one lambda|mu step multiplies any frequency by: the gain peaks inside the pass band, at k = (lambda + mu) /
 *  (2 lambda mu), a little over 1. Raised to the number of steps it is what the smoothing does to the surface's waves
 *  there; a wide pass band, or many steps, compounds it until the shape swells and ripples. */
inline double TaubinPeakGain(double Lambda, double Mu)
{
	if (Mu == 0.0) return 1.0;
	const double K = FMath::Clamp((Lambda + Mu) / (2.0 * Lambda * Mu), 0.0, 2.0);
	return FMath::Max(1.0, (1.0 - Lambda * K) * (1.0 - Mu * K));
}
/** The most the whole smoothing may multiply a frequency by (TaubinPeakGain to the steps): past it, refused. */
constexpr double MaxTaubinGrowth = 2.0;
/** Area-weighted vertex normals written as the mesh's corner normals (with white colour, no UV channel). Once Stop is set
 *  it ends at the next block of triangles or corners, the corner normals left part written: a stopped run is not used. */
void SetVertexNormals(McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop = nullptr);
/** The signed volume (divergence theorem); once Stop is set it ends at the next block of triangles with a partial sum. */
double Volume(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop = nullptr);

bool HandleCompileSculpt(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpSculpt
