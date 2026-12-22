// Copyright (c) 2025 EngineWire Contributors
//
// Guaranteed-manifold mesh booleans through Manifold (Lalish et al., github.com/elalish/manifold, Apache-2.0), and the
// repair that turns an imported triangle soup into a mesh Manifold accepts.
//
// Manifold's booleans are exact in topology: given closed oriented 2-manifold operands, every result is again a
// closed oriented 2-manifold (no holes, fins or flipped faces), however the operands overlap, including the coplanar
// and coincident cases other kernels leave cracked. Triangle groups (materials, sections) travel through it as runs
// with their own original IDs, and per-corner attributes (normals, UVs) as interpolated vertex properties, so a cut
// face takes the attributes of the operand that cut it.
//
// Repair, per shell, cheapest first:
//   1. exact: weld coincident vertices, drop degenerate and repeated triangles (a coincident front and back pair
//      both), split vertices where two fans touch, orient each shell consistently by a walk over its edges, flip a
//      shell that faces inward, close holes by triangulating each boundary loop (Liepa 2003: the triangulation whose
//      worst dihedral angle is least, then least area; ear clipping in the loop's best-fit plane past 200 edges), and
//      accept the shell only if Manifold accepts it and no two of its triangles cross. Geometry is kept as it was.
//   2. remesh: a shell the exact pass cannot close (non-manifold fins, a non-orientable surface, crossings) is rebuilt
//      as the zero level set of its robust signed distance: unsigned distance to the original triangles, signed by the
//      fast winding number (inside where w >= 1/2; Barill et al. 2018, after Jacobson et al. 2013), extracted by
//      Manifold::LevelSet, so the output is manifold by construction; attributes move over from the nearest original
//      triangle. The two-sided deviation from the original surface is measured and reported.
//   3. solidify: an open sheet that encloses no volume (a plane, a leaf card) has no inside; with a thickness it
//      becomes the slab of points within half the thickness of the sheet.
// The repaired shells are then unioned by Manifold, so shells that passed through each other end as one solid.

#pragma once

#include "MeshTopology.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace ewspatial
{
/** A mesh with per-corner attributes and a group (material or section) per triangle. */
struct AttributedMesh
{
    std::vector<Vec3> positions;
    std::vector<int32_t> indices;      // 3 per triangle, counter-clockwise from outside
    int numCornerProps = 0;            // attributes per corner
    std::vector<double> cornerProps;   // numCornerProps per corner, 3 corners per triangle
    std::vector<int32_t> triGroup;     // per triangle (empty: all group 0)
    int normalProp = -1;               // first of three corner props holding a normal, or -1
    std::vector<char> triClosure;      // per triangle, 1 where a repair added it to close an opening (empty: none)

    size_t NumTris() const { return indices.size() / 3; }
    int32_t Group(size_t tri) const { return triGroup.empty() ? 0 : triGroup[tri]; }
    bool Closure(size_t tri) const { return tri < triClosure.size() && triClosure[tri] != 0; }
    Mesh AsMesh() const
    {
        Mesh m;
        m.positions = positions;
        m.indices = indices;
        return m;
    }
};

enum class BoolOp
{
    Union,
    Difference,
    Intersection
};

/** One operand: its mesh, and how it combines with everything before it (the first operand's op is ignored). */
struct BoolOperand
{
    const AttributedMesh* mesh = nullptr;
    BoolOp op = BoolOp::Union;
};

struct ManifoldResult
{
    bool ok = false;
    std::string errorCode; // NOT_MANIFOLD, NON_FINITE_VERTEX, RESULT_TOO_LARGE, ... (Manifold::Error) or EXCEPTION
    std::string error;
    int failedOperand = -1;  // the operand Manifold refused, when one was
    AttributedMesh mesh;
    std::vector<int32_t> triOperand; // per output triangle: the operand it came from
    double volume = 0.0;
    double surfaceArea = 0.0;
    int genus = 0;
    size_t shells = 0;
    double seconds = 0.0;
};

/** Whether Manifold accepts the mesh as it is (after merging coincident open edges), and why not. */
/**
 * Called inside a catch (...): the exception being handled as an error code and message. OUT_OF_MEMORY for an
 * allocation that failed (Manifold's and the repair's buffers grow with the mesh), CANCELLED for a Stopped (a stop flag
 * was set), EXCEPTION with its text for anything else. Every function here that calls Manifold catches with it, so nothing thrown leaves the spatial core.
 */
void DescribeCurrentException(std::string& errorCode, std::string& error);

ManifoldResult ValidateManifold(const AttributedMesh& mesh);

/**
 * The CSG chain operand[0] op1 operand[1] op2 ...; all operands must have the same numCornerProps. With tolerance > 0
 * every operand carries it (Manifold::SetTolerance), so geometry closer than that counts as one: faces that are coplanar
 * to within it meet as coplanar and the slivers between them are collapsed, keeping the result a closed manifold.
 */
ManifoldResult Boolean(const std::vector<BoolOperand>& operands, double tolerance = 0.0);

/** The union of a manifold mesh's own shells: overlapping parts (after an append or an array) become one surface. */
ManifoldResult SelfUnion(const AttributedMesh& mesh);

struct RepairOptions
{
    enum class Mode
    {
        Auto,   // exact where it closes a shell, remesh where it does not
        Exact,  // only the exact pass: refuse a shell it cannot close
        Remesh  // remesh every shell
    };
    Mode mode = Mode::Auto;
    double weldTolerance = -1.0;   // < 0: 1e-6 of the bounds diagonal
    bool fillHoles = true;
    int resolution = 96;           // remesh grid cells along a shell's longest side, to start
    int maxResolution = 192;       // the remesh grid is refined up to this while its deviation exceeds the tolerance
    double deviationTolerance = 0.005; // the largest deviation aimed for, as a share of the mesh's bounds diagonal
    double solidifyThickness = -1.0; // < 0: an open sheet is thickened to 1/1000 of the bounds diagonal; 0: refused
    bool unionShells = true;       // union the repaired shells into one solid
    bool checkSelfIntersections = true;
    size_t maxOutputTriangles = 4000000;
    ParallelForFn parallelFor = SerialFor;
    // The remesh refines no further once this has passed (a grid already made is kept); max(): no deadline.
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
};

struct ShellRepair
{
    std::string tier; // already_manifold, exact, remesh, solidify, dropped, failed
    size_t triangles = 0;
    std::string reason; // why the exact pass did not close it, when it did not
};

struct RepairReport
{
    TopologyReport before;
    TopologyReport after;
    std::string tier; // the costliest tier any shell needed (already_manifold < exact < remesh < solidify)
    std::vector<ShellRepair> shells;
    size_t weldedVertices = 0;
    size_t removedDegenerate = 0;
    size_t removedDuplicate = 0;
    size_t splitVertices = 0;
    size_t flippedTriangles = 0;
    size_t holesFilled = 0;
    size_t droppedShells = 0; // shells with no volume and no thickness asked
    double remeshEdgeLength = 0.0;
    double solidifyThickness = 0.0; // the thickness open sheets were given, when any were
    // Distance between the result and the original, either way: the result's vertices, and the original's vertices and
    // triangle centroids, less original surface the result buries (inner walls a union removes). maxClosure is the
    // farthest any point of the result's surface lies from the original, the middle of a cap over a hole included.
    double maxDeviation = 0.0;
    double meanDeviation = 0.0;
    double maxClosure = 0.0;
    double diagonal = 0.0;        // the original's bounds diagonal, which the tolerance is a share of
    bool withinTolerance = true;  // maxDeviation <= deviationTolerance * diagonal
    bool ok = false;
    std::string errorCode;
    std::string error;
    double seconds = 0.0;
};

bool RepairToManifold(const AttributedMesh& input, const RepairOptions& options, AttributedMesh& output, RepairReport& report);

/** The level set of a scalar field as a guaranteed-manifold mesh (Manifold::LevelSet): inside where field > level. */
ManifoldResult LevelSetMesh(const std::function<double(const Vec3&)>& field, const Box& bounds, double edgeLength,
                            double level, const ParallelForFn& parallelFor);
} // namespace ewspatial
