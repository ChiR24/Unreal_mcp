// Copyright (c) 2025 EngineWire Contributors
//
// The pieces of RepairToManifold (ManifoldOps.h), one tier per file: the exact pass (RepairExact.cpp, its hole
// filling in RepairHoles.cpp), the remesh and solidify (RepairRemesh.cpp), the exact thickening of sheets
// (RepairThicken.cpp), the attribute transfer onto a rebuilt surface (RepairTransfer.cpp), the deviation measure
// (RepairDeviation.cpp), and the preparation they share (RepairShell.cpp). Used only inside the module.

#pragma once

#include "FastWindingNumber.h"
#include "ManifoldOps.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ewspatial
{
namespace repair
{
struct WorkTri
{
    int32_t v[3];
    int64_t cp[3]; // corner attribute rows in the pool
    int32_t group;
    bool closure = false; // added by the repair to close an opening (a cap, a slab's rim)
};

inline uint64_t UEdge(int32_t a, int32_t b)
{
    const uint32_t lo = static_cast<uint32_t>(std::min(a, b)), hi = static_cast<uint32_t>(std::max(a, b));
    return (static_cast<uint64_t>(lo) << 32) | hi;
}

inline void Flip(WorkTri& t)
{
    std::swap(t.v[1], t.v[2]);
    std::swap(t.cp[1], t.cp[2]);
}

struct ShellOutcome
{
    bool ok = false;
    std::string tier;
    std::string reason;
    AttributedMesh mesh;
};

/** The welded working set: positions, triangles, and the corner attribute rows they point into. */
struct WorkMesh
{
    std::vector<Vec3> positions;
    std::vector<WorkTri> tris;
    std::vector<double> pool;
    int numProps = 0;
    int normalProp = -1;
};

AttributedMesh Assemble(const std::vector<Vec3>& positions, const std::vector<WorkTri>& tris, const std::vector<double>& pool,
                        int numProps, int normalProp);
double SignedVolume(const std::vector<Vec3>& p, const std::vector<WorkTri>& tris);
double Area(const std::vector<Vec3>& p, const std::vector<WorkTri>& tris);

/** Weld within tolerance, drop degenerate and repeated triangles (a coincident front and back pair both). */
void Prepare(const AttributedMesh& input, double tolerance, WorkMesh& work, RepairReport& report);

/** Triangles grouped into shells: joined through shared vertices. */
std::vector<std::vector<WorkTri>> SplitShells(const WorkMesh& work);

struct Deviation
{
    double max = 0.0;
    double mean = 0.0;
    double closure = 0.0; // the farthest any point of the result lies from the original (the middle of a cap included)
};

/** Two-sided distance between a result and its original: the result's vertices, and the original's vertices and
 *  centroids less what the result buries (|winding| >= 0.75, the inner walls a union removes). closure adds the
 *  result's centroids, which reach across the holes a cap closes. */
Deviation MeasureDeviation(const Mesh& original, const AttributedMesh& result, const ParallelForFn& parallelFor);

/**
 * Hole triangulation by dynamic programming over the loop (Liepa, "Filling Holes in Meshes", SGP 2003): among all
 * triangulations of the boundary polygon, the one whose largest dihedral angle (between neighbouring new triangles,
 * and between a new triangle and the mesh face across a boundary edge) is smallest, ties broken by least area.
 * O(n^3) in the loop length. boundaryNormal[i] is the unit normal of the mesh face across loop edge i -> i+1.
 */
std::vector<std::array<int, 3>> FillHoleLiepa(const std::vector<Vec3>& p, const std::vector<Vec3>& boundaryNormal);

/** Closes every boundary loop of an oriented shell; on failure outcome.reason says why. */
bool CloseHoles(std::vector<Vec3>& positions, std::vector<WorkTri>& tris, std::vector<double>& pool, int numProps, int normalProp,
                const RepairOptions& options, RepairReport& report, ShellOutcome& outcome);

/** The exact pass on one shell; on failure outcome.reason says what stopped it and the shell is left for the remesh. */
bool ExactShell(std::vector<Vec3>& positions, std::vector<WorkTri> tris, std::vector<double>& pool, int numProps, int normalProp,
                const RepairOptions& options, RepairReport& report, ShellOutcome& outcome);

/** Whether some edge of the shell is used by one triangle only. */
bool HasRim(const std::vector<WorkTri>& tris);

/** An open, consistently oriented sheet offset thickness/2 to each side along its vertex normals and closed along its
 *  rim (RepairThicken.cpp); false, with outcome.reason, when the slab is not a clean solid. */
bool ThickenSheet(const std::vector<Vec3>& positions, const std::vector<WorkTri>& tris, const std::vector<double>& pool, int numProps,
                  int normalProp, double thickness, const RepairOptions& options, ShellOutcome& outcome);

/** Every corner attribute and the groups onto a rebuilt surface, from the original's nearest triangle of the chart (no
 *  UV seam or colour break inside) nearest the new triangle's centroid (RepairTransfer.cpp). */
void TransferAttributes(const AttributedMesh& source, const FastWindingNumber& sourceTree, AttributedMesh& target,
                        const ParallelForFn& parallelFor);

/** The remesh (thickness 0) or solidify (thickness > 0) of one shell as a level set through Manifold. */
bool RemeshShell(const AttributedMesh& source, const RepairOptions& options, double thickness, ShellOutcome& outcome, double& edgeLength);

/**
 * The repaired shells unioned into output, at most maxTriangles, bounded before the union runs and checked before
 * anything measures its result: RESULT_TOO_LARGE when the shells alone, or with the pairs of their triangles that cross
 * (counted only up to what fits: a union adds at most 12 triangles a crossing pair, its cut ending at two edge-face
 * crossings, each a new vertex on at most three faces that each take two more triangles a vertex), could make more,
 * and when the union made more; UNION_FAILED when Manifold refused them.
 */
bool UnionWithin(const std::vector<AttributedMesh>& shells, size_t maxTriangles, const ParallelForFn& parallelFor, AttributedMesh& output,
                 std::string& errorCode, std::string& error);

/** The remesh, its grid doubled from options.resolution up to options.maxResolution (and the memory cap) until its
 *  deviation from the source is at most allowed; with shellThickness > 0 (an open surface), a shell around the
 *  surface at least two cells thick is tried at each grid too. The closest result is kept (its tier says which). */
bool RemeshWithin(const AttributedMesh& source, const RepairOptions& options, double allowed, double shellThickness, ShellOutcome& outcome,
                  double& edgeLength, double& deviation, double& thicknessUsed);
} // namespace repair
} // namespace ewspatial
