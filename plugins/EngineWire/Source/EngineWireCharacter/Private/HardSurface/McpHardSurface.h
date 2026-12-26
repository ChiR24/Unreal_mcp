// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "McpSpatialCore.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

class FJsonObject;
class UStaticMesh;

// Hard-surface modeling (manage_geometry compile_hard_surface, audit_hard_surface). A model is a program: parts
// (boxes with rounded edges, cylinders, spheres, capsules, extruded and turned profiles, tubes along a curve, subdivision
// cages, existing meshes), each placed, repeated in a line or around an axis, and united with, cut from or intersected with
// everything before it.
// The program is evaluated twice, independently:
// - as a mesh: each part tessellated within the chord tolerance (a cage refined by Catmull-Clark with DeRose's
//   semi-sharp creases), the chain run exactly through Manifold, normals split at hard edges;
// - as a signed distance: the exact SDF of each primitive (Quilez), folded by min/max. Every fold keeps the function
//   1-Lipschitz, so |f(p)| never exceeds p's distance to the program's surface: a surface point of the mesh with |f| >
//   tolerance proves the mesh is that far off, and a point the mesh and the sign of f classify differently, with |f| >
//   tolerance, proves a missing or extra piece of solid.
namespace McpHardSurface
{
enum class EShape : uint8
{
	Box,      // size (full extents), bevel (edge radius)
	Cylinder, // radius, height, along local Z
	Sphere,   // radius
	Capsule,  // radius, height (end to end, caps included), along local Z
	Prism,    // profile (a simple polygon in local XY), height along Z, centred; its corners and its rims can be rounded
	Lathe,    // profile (a simple polygon of [distance from the axis, z]) turned about local Z, its corners rounded
	Tube,     // points, a curve through them, and a radius at each; closed to a ring, or its ends round or flat
	Cage,     // a polygon cage refined by Catmull-Clark: cageVertices, cageFaces, creases, corners, levels
	Mesh      // a static mesh asset (LOD 0), closed by the exact repair when it is not a closed manifold
};

struct FCrease
{
	int32 A = 0;
	int32 B = 0;
	double Sharpness = 0.0; // 0 smooth; each level of refinement takes one off; >= 10 counts as infinitely sharp
};

struct FPart
{
	FString Name;
	EShape Shape = EShape::Box;
	McpSpatial::EBoolOp Op = McpSpatial::EBoolOp::Union;
	FTransform Placement = FTransform::Identity; // rotation and location only
	FVector3d Size = FVector3d(100.0);
	double Bevel = 0.0;
	double Radius = 50.0;
	double Height = 100.0;
	TArray<FVector2d> Profile;
	double CornerRadius = 0.0; // Prism, Lathe: of the profile's corners
	// Tube
	TArray<FVector3d> Points;
	TArray<double> Radii; // one a point; without them Radius is that of all
	bool bClosed = false;
	bool bFlatEnds = false;
	// Cage
	TArray<FVector3d> CageVertices;
	TArray<TArray<int32>> CageFaces;
	TArray<FCrease> Creases;
	TMap<int32, double> Corners; // vertex sharpness
	int32 Levels = 2;
	// Mesh: the asset's LOD 0 as read on the game thread (ReadMeshParts), and its package, which the compile never writes,
	// and the asset itself (wherever it is renamed or moved to meanwhile; touched on the game thread only).
	FString MeshPath;
	FString MeshPackage;
	TWeakObjectPtr<UStaticMesh> MeshAsset;
	TSharedPtr<const McpSpatial::FMesh, ESPMode::ThreadSafe> MeshData;
	// Repetition: Count copies Step apart, then RadialCount copies turned evenly about RadialAxis through RadialCenter.
	int32 Count = 1;
	FVector3d Step = FVector3d::ZeroVector;
	int32 RadialCount = 1;
	FVector3d RadialAxis = FVector3d::UnitZ();
	FVector3d RadialCenter = FVector3d::ZeroVector;
	int32 Material = 0;
};

struct FProgram
{
	TArray<FPart> Parts;
	double Tolerance = 0.05;    // chord tolerance of the tessellation, in cm
	double HardAngleDeg = 30.0; // edges sharper than this get split normals
	double UvScale = 100.0;     // cm per UV unit of the box projection
	double Precision = -1.0;    // the booleans' tolerance in cm (< 0: 2e-6 of the model's size)
	bool bRepair = true;        // collapse or turn the degenerate and sliver triangles the booleans leave
	int64 MeshBytes = 0;        // what its mesh parts hold as read (ReadMeshParts)
};

/** One placed copy of a part (repetitions expanded): the part's mesh, tessellated once in its own space and shared by
 *  every copy, and where this copy puts it. */
struct FInstance
{
	int32 Part = 0;
	FTransform Placement = FTransform::Identity;
	TSharedPtr<const McpSpatial::FMesh, ESPMode::ThreadSafe> Local;
	double ChordError = 0.0; // the most the tessellation lies from the exact surface
	// For a part with no exact distance of its own (a cage, a mesh, whatever is swept): its surface as a winding-number tree.
	TSharedPtr<McpSpatial::FWindingNumber, ESPMode::ThreadSafe> Surface;
	/** The copy's mesh in model space, made only where a consumer needs one of its own (the engine kernel). */
	McpSpatial::FMesh Placed() const;
	/** The copy's model-space bounds added to Box. */
	void AddBounds(FBox3d& Box) const;
};

/** A program's ceiling, checked before anything is tessellated: the copies of its parts, and the triangles those copies
 *  hand the booleans (every copy is converted and held by Manifold at once, some HeldTriangleBytes a triangle, as are a
 *  proof's trees over the mesh it checks). */
constexpr int32 MaxProgramCopies = 4096;
constexpr int64 MaxProgramTriangles = 2000000;
constexpr int64 HeldTriangleBytes = 600;

/** Reads a program from JSON ({parts, tolerance, hardAngle, uvScale}), on the game thread: a mesh part's asset is found
 *  and its package noted, not yet read. False with OutError on a bad one, BUDGET_EXCEEDED past the ceiling of copies or
 *  of the other parts' triangles. ReadMeshParts follows before the program is expanded. */
bool ParseProgram(const TSharedPtr<FJsonObject>& Json, FProgram& Out, FString& OutError, FString& OutCode);

/** A mesh part's asset found and its package noted (game thread); ASSET_NOT_FOUND. */
bool LoadMeshPart(FPart& Part, int32 Index, FString& OutError, FString& OutCode);

/** Every mesh part's LOD 0 read into Part.MeshData (game thread), each asset once, shared by the parts that name it;
 *  BUDGET_EXCEEDED as soon as the triangles read pass the ceiling, OPERAND_UNREADABLE, ASSET_NOT_FOUND. Hold is asked
 *  for what the parts will hold before each asset is read (by its render data), then as read (Program.MeshBytes), and
 *  stops the reads when it refuses (having set OutError and OutCode). */
bool ReadMeshParts(FProgram& Program, TFunctionRef<bool(int64 Bytes)> Hold, FString& OutError, FString& OutCode);

/** The triangles a part's own mesh has, by the same segment rule the shapes are tessellated with. */
int64 PartTriangles(const FPart& Part, double Tolerance, double HardAngleDeg);

/** The triangles the program's copies hand the booleans (mesh parts count once read). */
int64 ProgramTriangles(const FProgram& Program);

/** BUDGET_EXCEEDED when the program makes more copies or triangles than the ceiling (mesh parts count once read). */
bool CheckBudget(const FProgram& Program, FString& OutError, FString& OutCode);

/** The parts tessellated and repetitions expanded; false with an error when a cage is not a closed oriented surface, or
 *  CANCELLED once Stop is set. Off the game thread: it reads no object. Admit is asked for the triangles the copies will
 *  hand the booleans in all whenever that count can grow past what was admitted before (a mesh part's exact repair:
 *  before it runs, at the most its hole filling gives, and after, as repaired), and once more as expanded; its refusal
 *  (having set OutError and OutCode) stops the expansion. */
bool Expand(const FProgram& Program, TArray<FInstance>& Out, FString& OutError, FString& OutCode, const std::atomic<bool>* Stop,
	TFunctionRef<bool(int64 Triangles, FString& OutError, FString& OutCode)> Admit);

/** Circle segments that keep a circle of Radius within Tolerance of its polygon (the sagitta). */
int32 SegmentsFor(double Radius, double Tolerance);
/** The sides of a cylinder, capsule or sphere: those segments, and at least so many that each turns less than the hard angle, so
 *  a round part shades round: a rod of 8 sides turned 45 degrees at each, and every one was a hard edge. */
int32 RoundSides(double Radius, double Tolerance, double HardAngleDeg);
/** The rings of a hemisphere with that many sides: none turns further than a side does. */
int32 RoundRings(int32 Sides);

/** Primitive meshes (right-hand outward, 9 corner props: normal, colour, one UV channel), in the part's own space. */
McpSpatial::FMesh MakeBox(const FVector3d& Size, double Bevel, double Tolerance, double& OutChord);
McpSpatial::FMesh MakeCylinder(double Radius, double Height, double Tolerance, double HardAngleDeg, double& OutChord);
McpSpatial::FMesh MakeSphere(double Radius, double Tolerance, double HardAngleDeg, double& OutChord);
McpSpatial::FMesh MakeCapsule(double Radius, double Height, double Tolerance, double HardAngleDeg, double& OutChord);

/** A polygon cage (faces counter-clockwise seen from outside). */
struct FCage
{
	TArray<FVector3d> Vertices;
	TArray<TArray<int32>> Faces;
	TMap<TPair<int32, int32>, double> EdgeSharpness; // keyed (min, max)
	TMap<int32, double> VertexSharpness;
};

/** Whether every edge of the cage joins exactly two faces running opposite ways (a closed oriented surface). */
bool CheckCage(const FCage& Cage, FString& OutProblem);

/**
 * One level of Catmull-Clark refinement with semi-sharp creases (DeRose, Kass and Truong, SIGGRAPH 1998): face, edge
 * and vertex points; an edge of sharpness s >= 1 takes the crease rule, 0 < s < 1 blends the smooth and crease rules
 * by s; a vertex on two sharp edges takes the crease rule (blended by their mean sharpness), on three or more (or a
 * sharp corner) stays put. Every child edge's sharpness is its parent's less one. Returns an all-quad cage.
 */
FCage CatmullClarkStep(const FCage& Cage);

/** Levels of refinement, then the quads split along the shorter diagonal, as a mesh. */
McpSpatial::FMesh SubdivideCage(const FCage& Cage, int32 Levels);

/** The exact signed distance of a part's own shape at a point in the part's space (negative inside). */
double PrimitiveDistance(const FPart& Part, const FInstance& Instance, const FVector3d& Local);

/** The program's signed distance at a model-space point: the chain folded by min (union) and max (cut, intersect). */
double ProgramDistance(const FProgram& Program, TArrayView<const FInstance> Instances, const FVector3d& P);

/** What an edge has to turn past the hard angle to be hard, in degrees. A round part cut into equal sides can turn exactly the
 *  angle at each (12 sides: 30, the default), and rounding made one or two of them hard: a facet on a round part. */
constexpr double HardEdgeMarginDeg = 0.1;

/**
 * The faces around each vertex split into wedges by hard edges (an edge of two faces whose normals differ by more than
 * HardAngleDeg and the margin, or any edge not shared by exactly two): OutWedge holds one id per triangle corner, equal for corners
 * smoothed together. OutWeldId maps each vertex to one id per distinct position.
 */
void HardEdgeWedges(const McpSpatial::FMesh& Mesh, double HardAngleDeg, TArray<int32>& OutWedge, TArray<FVector3d>& OutFaceNormal, TArray<int32>& OutWeldId);

/** Each wedge's normal, not of unit length: its faces' normals weighted by the angle each spans at the vertex. */
TMap<int32, FVector3d> WedgeNormals(const McpSpatial::FMesh& Mesh, const TArray<int32>& Wedge, const TArray<FVector3d>& FaceNormal);

/** Corner normals: one per wedge (HardEdgeWedges, WedgeNormals). */
void SplitHardNormals(McpSpatial::FMesh& Mesh, double HardAngleDeg);

/**
 * Removes what a boolean leaves degenerate, keeping a closed manifold closed: an edge shorter than MinEdge is collapsed
 * (refused where it would pinch the surface), and a cap (a corner within MinEdge of the opposite edge) has that edge
 * flipped. Returns the edits made; corner props are reset (normals and UVs are made after).
 */
int32 CleanDegenerates(McpSpatial::FMesh& Mesh, double MinEdge, double MaxMove = 0.0, double SliverWidth = 0.0, double SliverAngleDeg = 1.0);

/** The width under which a needle is a sliver: a thousandth of the model's size, or less where a part has narrower needles of its
 *  own (the strips of a small bevel along a long edge). Those are the shape asked for, neither to be cleaned nor counted. */
double SliverWidthOf(const FProgram& Program, TArrayView<const FInstance> Instances, double Diagonal, double SliverAngleDeg = 1.0);

/** Box-projected UVs (by each triangle's dominant axis), UvScale cm per unit, into the mesh's first UV channel. */
void BoxProjectUvs(McpSpatial::FMesh& Mesh, double UvScale);

/** Fills a mesh's 9 corner props: the face normal, white, and UV 0. */
void FillCornerProps(McpSpatial::FMesh& Mesh);

struct FAuditOptions
{
	int32 SurfaceSamples = 4096;
	int32 VolumeSamples = 20000;
	double Tolerance = -1.0;     // < 0: the program's tolerance (its measured chord error when larger) plus 1e-4 of the size
	double HardAngleDeg = 30.0;
	double MinThickness = 0.0;   // 0: not checked
	double MinAngleDeg = 1.0;    // triangles with a smaller angle are slivers
	double MaxSliverShare = 0.02;
};

/**
 * The checks of a built mesh (model space, corner normals in props 0-2): manifold (closed, oriented, no crossing
 * triangles), program (surface within tolerance of the program's surface, solid where the program is solid),
 * hard_edges (split normals across edges sharper than the hard angle, shared across gentle ones), slivers, thickness.
 * Program and Instances may be null/empty: the program rules are then not checked. Null once Stop is set.
 */
TSharedPtr<FJsonObject> Audit(const McpSpatial::FMesh& Mesh, const FProgram* Program, TArrayView<const FInstance> Instances, const FAuditOptions& Options,
	const std::atomic<bool>* Stop = nullptr);

/** The chain through Manifold (or, with bEngineKernel, through the engine's own mesh boolean, which makes objects and so
 *  runs on the game thread), materials by group; CANCELLED once Stop is set. */
bool Evaluate(const FProgram& Program, TArray<FInstance>& Instances, bool bEngineKernel, McpSpatial::FMesh& OutMesh, TSharedPtr<FJsonObject>& OutStats,
	FString& OutError, FString& OutCode, const std::atomic<bool>* Stop = nullptr);
} // namespace McpHardSurface
