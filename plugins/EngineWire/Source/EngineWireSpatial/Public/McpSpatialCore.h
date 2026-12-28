// Copyright (c) 2025 EngineWire Contributors
//
// The spatial core, for the rest of the plugin:
// - Booleans through Manifold: closed oriented manifold operands give a closed oriented manifold result, whatever
//   the overlap (coplanar faces included). Triangle groups (materials) and per-corner attributes (normals, UVs) carry
//   through; a cut face takes the attributes of the operand that cut it.
// - Fast winding numbers (Barill et al., SIGGRAPH 2018): inside/outside of any triangle soup in O(log m) per point,
//   robust to holes, flipped faces and self-intersections.
// - Topology checks and the repair of an imported mesh to manifold: exact where the shell can be closed as it is,
//   a winding-number signed-distance remesh where it cannot (see Private/Core/ManifoldOps.h for the tiers).
// Nothing of Manifold leaves this module, and no C++ exception: every function here catches what Manifold or the core
// throws (an allocation that fails, among others) and reports it as ErrorCode OUT_OF_MEMORY or EXCEPTION. A mesh that
// breaks FMesh's own rules (an index naming no position, attributes or groups of the wrong count) is refused with
// INVALID_ARGUMENT before anything reads it.

#pragma once

#include "CoreMinimal.h"

#include <atomic>

namespace ewspatial
{
class FastWindingNumber;
}

namespace McpSpatial
{
/** A triangle mesh with per-corner attributes and a group per triangle. Positions in any consistent unit. */
struct FMesh
{
    TArray<FVector3d> Positions;
    TArray<int32> Indices;       // 3 per triangle, counter-clockwise seen from outside by the right-hand rule (positive
                                 // volume); Unreal's own triangles wind the other way, and its converters turn them
    int32 NumCornerProps = 0;    // attributes per triangle corner
    TArray<double> CornerProps;  // NumCornerProps per corner
    TArray<int32> TriGroups;     // per triangle (empty: all 0)
    int32 NormalProp = -1;       // first of the three corner props holding a normal, or -1

    int32 NumTriangles() const { return Indices.Num() / 3; }
};

struct FTopology
{
    int32 Vertices = 0;
    int32 Triangles = 0;
    int32 Edges = 0;
    int32 BoundaryEdges = 0;
    int32 NonManifoldEdges = 0;
    int32 InconsistentEdges = 0;
    int32 DegenerateTriangles = 0;  // a repeated or missing corner
    int32 ZeroAreaTriangles = 0;    // three distinct corners on (nearly) one line: still joined at the edges
    int32 DuplicateTriangles = 0;
    int32 NonManifoldVertices = 0;
    int32 Components = 0;
    int32 BoundaryLoops = 0;
    int32 SelfIntersections = 0;
    bool bSelfIntersectionsChecked = false;
    double Volume = 0.0;
    double Area = 0.0;
    int32 Genus = 0;
    bool bClosed = false;
    bool bOriented = false;
    bool bManifold = false; // closed, oriented, no fan-touching vertex, no degenerate or repeated triangle
    FString ErrorCode;      // set when the mesh could not be measured (INVALID_ARGUMENT, OUT_OF_MEMORY): all else is 0
    FString Error;
};

enum class EBoolOp : uint8
{
    Union,
    Difference,
    Intersection
};

struct FBoolOperand
{
    const FMesh* Mesh = nullptr;
    EBoolOp Op = EBoolOp::Union; // how it combines with everything before it; the first operand's is ignored
    // Where the mesh is placed, or null where it is used as it is: its positions are moved, and its normal attribute
    // turned, as the boolean reads them, so copies of one mesh need no copy each. Its scale must keep the winding
    // (every axis positive), or the operand is refused.
    const FTransform* Placement = nullptr;
};

struct FResult
{
    bool bOk = false;
    FString ErrorCode;
    FString Error;
    int32 FailedOperand = INDEX_NONE;
    FMesh Mesh;
    TArray<int32> TriOperand; // per result triangle: the operand it came from
    double Volume = 0.0;
    double SurfaceArea = 0.0;
    int32 Genus = 0;
    int32 Shells = 0;
    double Seconds = 0.0;
};

/** Measures the mesh: holes, fins, flipped faces, repeats, shells, volume, genus, optionally the triangles that cross by
 *  more than WeldTolerance. Once Stop
 *  is set the weld, the edge pass and the crossing sweep end where they are, and the answer carries ErrorCode CANCELLED. */
ENGINEWIRESPATIAL_API FTopology Analyze(const FMesh& Mesh, double WeldTolerance, bool bCheckSelfIntersections, const std::atomic<bool>* Stop = nullptr);

/**
 * The pairs of triangles that cross each other by more than WeldTolerance (sharing no corner once positions within it are
 * welded), by the mesh's own triangle indices, at most MaxPairs. The same BVH sweep and exact test Analyze counts with. Once Stop is
 * set the weld and the sweep end where they are and nothing is returned: a caller that passes Stop checks it before
 * taking an empty answer for "nothing crosses".
 * Sides (none, or one a triangle: 1 or 2 for a side that moves as one piece, 0 for what is of neither) leaves out the pairs
 * within a side: posing a mesh about one joint cannot make them cross anew, and they are nearly all there is to test.
 */
ENGINEWIRESPATIAL_API TArray<TPair<int32, int32>> CrossingTriangles(const FMesh& Mesh, double WeldTolerance, int32 MaxPairs = 100000,
    const std::atomic<bool>* Stop = nullptr, TArrayView<const uint8> Sides = TArrayView<const uint8>());

/** Whether Manifold accepts the mesh as it is (coincident open edges merged). */
ENGINEWIRESPATIAL_API FResult Validate(const FMesh& Mesh);

/**
 * Operand[0] op1 Operand[1] op2 ... through Manifold. Every operand must carry the same corner attributes. Tolerance > 0:
 * geometry closer than that counts as one (coplanar to within it is coplanar, slivers thinner are collapsed); 0 keeps
 * Manifold's own precision (exact, with symbolic perturbation).
 */
ENGINEWIRESPATIAL_API FResult Boolean(TArrayView<const FBoolOperand> Operands, double Tolerance = 0.0);

/** The union of a manifold mesh's own shells (overlapping parts after an append or array become one surface). */
ENGINEWIRESPATIAL_API FResult SelfUnion(const FMesh& Mesh);

enum class ERepairMode : uint8
{
    Auto,   // exact where it closes a shell, remesh where it does not
    Exact,  // only the exact pass; a shell it cannot close is refused
    Remesh  // remesh every shell
};

struct FRepairOptions
{
    ERepairMode Mode = ERepairMode::Auto;
    double WeldTolerance = -1.0;      // < 0: 1e-6 of the bounds diagonal
    bool bFillHoles = true;
    int32 Resolution = 96;            // remesh cells along a shell's longest side, to start
    int32 MaxResolution = 192;        // the remesh grid is refined up to this while it deviates more than the tolerance
    double DeviationTolerance = 0.005; // the largest deviation aimed for, as a share of the bounds diagonal
    double SolidifyThickness = -1.0;  // < 0: an open sheet becomes a slab 1/1000 of the bounds diagonal thick; 0: dropped
    bool bUnionShells = true;
    bool bCheckSelfIntersections = true;
    int32 MaxOutputTriangles = 4000000;
    double BudgetSeconds = -1.0;      // > 0: the remesh refines no further once this much time has passed
};

struct FShellRepair
{
    FString Tier; // already_manifold, exact, remesh, solidify, dropped, failed
    int32 Triangles = 0;
    FString Reason;
};

struct FRepairReport
{
    FTopology Before;
    FTopology After;
    FString Tier;
    TArray<FShellRepair> Shells;
    int32 WeldedVertices = 0;
    int32 RemovedDegenerate = 0;
    int32 RemovedDuplicate = 0;
    int32 SplitVertices = 0;
    int32 FlippedTriangles = 0;
    int32 HolesFilled = 0;
    int32 DroppedShells = 0;
    double RemeshEdgeLength = 0.0;
    bool bOutOfTime = false;          // BudgetSeconds ran out, so a remesh may be coarser than the tolerance asked
    double SolidifyThickness = 0.0; // the thickness open sheets were given, when any were
    double MaxDeviation = 0.0;  // the result's vertices from the original, and the original's unburied surface from it
    double MeanDeviation = 0.0;
    double MaxClosure = 0.0;    // the farthest any point of the result lies from the original (a cap's middle included)
    double Diagonal = 0.0;      // the original's bounds diagonal
    bool bWithinTolerance = true;
    bool bOk = false;
    FString ErrorCode;
    FString Error;
    double Seconds = 0.0;
};

ENGINEWIRESPATIAL_API bool Repair(const FMesh& Input, const FRepairOptions& Options, FMesh& Output, FRepairReport& Report);

/**
 * Fast winding numbers over a triangle soup (Barill et al. 2018): a BVH whose nodes carry the order-2 Taylor
 * expansion of their dipole field, taken whole when the point is beyond Beta times the node's radius, exact solid
 * angles otherwise. Query is thread-safe after Build.
 */
class ENGINEWIRESPATIAL_API FWindingNumber
{
public:
    FWindingNumber();
    ~FWindingNumber();
    FWindingNumber(FWindingNumber&&);
    FWindingNumber& operator=(FWindingNumber&&);

    /** False, and the tree left empty, when an index names no position, the indices are not whole triangles, the tree
     *  could not be allocated, or Stop was set while it was built (checked at every node). */
    bool Build(TArrayView<const FVector3d> Positions, TArrayView<const int32> Indices, double Beta = 2.0, int32 Order = 2,
        const std::atomic<bool>* Stop = nullptr);
    bool IsEmpty() const;
    int32 NumTriangles() const;
    FBox3d Bounds() const;

    /** The winding number at P: about 1 inside a closed outward surface, 0 outside, graded for open soups. */
    double Query(const FVector3d& P) const;
    /** Many points at once, in parallel; Out has one value per point (a shorter Out takes the first points only). */
    void QueryMany(TArrayView<const FVector3d> Points, TArrayView<double> Out) const;
    /** The direct O(m) sum, for checks. */
    double QueryExact(const FVector3d& P) const;
    /** Distance to the nearest triangle (and which, with barycentrics). When the mesh is empty or nothing lies within
     *  MaxDistance, OutTriangle is INDEX_NONE and the distance is no distance (MaxDistance or larger): test the triangle. */
    double NearestDistance(const FVector3d& P, int32& OutTriangle, FVector3d& OutBarycentric, double MaxDistance = 1e300) const;

private:
    TUniquePtr<ewspatial::FastWindingNumber> Impl;
};
} // namespace McpSpatial
