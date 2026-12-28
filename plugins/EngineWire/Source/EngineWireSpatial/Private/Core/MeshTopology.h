// Copyright (c) 2025 EngineWire Contributors
//
// What makes a triangle mesh a closed oriented 2-manifold, measured: edges with one face (holes), edges with three or
// more (non-manifold fins), edges two faces walk the same way (flipped faces), zero-area and repeated triangles,
// pairs of triangles that pass through each other, and the shells. The checks Manifold's constructor makes, plus the
// self-intersections it does not.

#pragma once

#include "SpatialMath.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace ewspatial
{
/** Runs body(i) for i in [0, n), possibly in parallel; the engine side passes its ParallelFor. */
using ParallelForFn = std::function<void(size_t n, const std::function<void(size_t)>& body)>;
void SerialFor(size_t n, const std::function<void(size_t)>& body);

struct TopologyReport
{
    size_t vertices = 0;
    size_t triangles = 0;
    size_t edges = 0;
    size_t boundaryEdges = 0;     // used by one triangle
    size_t nonManifoldEdges = 0;  // used by three or more
    size_t inconsistentEdges = 0; // two triangles walk it the same way: one of them faces the wrong side
    size_t degenerateTriangles = 0; // a repeated or missing corner: no triangle at all
    size_t zeroAreaTriangles = 0;   // three distinct corners on (nearly) one line: joined at its edges, but no area or normal
    size_t duplicateTriangles = 0;  // the same three corners as an earlier triangle, either winding
    size_t nonManifoldVertices = 0; // the triangles round a vertex form more than one fan
    size_t components = 0;          // edge-connected shells
    size_t selfIntersections = 0;   // pairs of triangles whose interiors cross (only when asked)
    bool selfIntersectionsChecked = false;
    size_t boundaryLoops = 0;
    double volume = 0.0;  // signed: positive for an outward-facing closed mesh
    double area = 0.0;
    int genus = 0;        // from Euler's formula, meaningful only when closed and manifold
    bool closed = false;  // no boundary and no non-manifold edge
    bool oriented = false; // no inconsistent edge
    bool Manifold() const
    {
        return closed && oriented && nonManifoldVertices == 0 && degenerateTriangles == 0 && duplicateTriangles == 0;
    }
};

/**
 * Measures the mesh. Positions closer than weldTolerance count as one vertex (0: identical positions; negative:
 * the mesh's own indices, no welding); the
 * self-intersection sweep (a triangle BVH, an exact Guigue-Devillers test) runs when checkSelfIntersections is set.
 * The weld, the edge pass and the sweep each check stop (see CheckStop).
 */
TopologyReport AnalyzeTopology(const Mesh& mesh, double weldTolerance, bool checkSelfIntersections,
                               const ParallelForFn& parallelFor = SerialFor, StopFlag stop = nullptr);

/** Welds positions within tolerance (a hash grid of cell size tolerance); returns the old-to-new vertex map. */
std::vector<int32_t> WeldPositions(const std::vector<Vec3>& positions, double tolerance, std::vector<Vec3>& outPositions,
                                   StopFlag stop = nullptr);

/**
 * Pairs of triangles whose interiors cross by more than depth, and by more than Manifold's precision, at most
 * maxPairs. depth is the caller's weld tolerance: corners that close count as one place, so a crossing no deeper is a touch.
 * An asset keeps its corners as floats, and that rounding alone pushes a corner lying on a face through it.
 * side (empty, or one a triangle): triangles of one side other than 0 stand still to each other, and their pairs are left out.
 */
std::vector<std::pair<int32_t, int32_t>> FindSelfIntersections(const Mesh& mesh, size_t maxPairs,
                                                               const ParallelForFn& parallelFor = SerialFor,
                                                               StopFlag stop = nullptr, double depth = 0.0,
                                                               const std::vector<uint8_t>& side = {});

/** Whether two triangles cross: their intersection is more than a touch along the boundaries. Exact on doubles. */
bool TrianglesIntersect(const Vec3& a0, const Vec3& a1, const Vec3& a2, const Vec3& b0, const Vec3& b1, const Vec3& b2);
} // namespace ewspatial
