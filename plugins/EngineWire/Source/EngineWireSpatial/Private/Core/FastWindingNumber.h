// Copyright (c) 2025 EngineWire Contributors
//
// Fast winding numbers for triangle soups (Barill, Dickson, Schmidt, Levin and Jacobson, "Fast Winding Numbers for
// Soups and Clouds", SIGGRAPH 2018).
//
// The generalized winding number w(q) = 1/(4 pi) * integral over the surface of (x - q).n / |x - q|^3 dA is 1 inside a
// closed, outward-facing surface, 0 outside, and degrades gracefully on soups with holes, flipped or duplicated
// triangles and self-intersections (Jacobson, Kavan and Sorkine-Hornung, "Robust Inside-Outside Segmentation using
// Generalized Winding Numbers", SIGGRAPH 2013), so w(q) >= 0.5 is the inside test for meshes that are not watertight.
//
// The direct sum is O(m) per query. Here the triangles sit in a bounding volume hierarchy; each node keeps the
// order-0, 1 and 2 Taylor coefficients of the dipole field of its triangles about their area-weighted centre, the
// exact surface moments (the order-2 term integrates (x - p)(x - p)^T over each triangle exactly, not only at its
// centroid). A query far from a node (|q - p| > beta * r, r the node's radius about p) takes the node's expansion; a
// near node is opened, and a near leaf is summed exactly with the solid angle of each triangle. That is O(log m) per
// query for well-separated points with a truncation error that falls as (r / |q - p|)^3, the paper's scheme with the
// paper's default beta = 2.
//
// Also here: the triangle BVH answers nearest-surface distance, the unsigned half of a signed distance whose sign is
// the winding number (the robust signed distance the repair remeshes).

#pragma once

#include "SpatialMath.h"

#include <array>
#include <vector>

namespace ewspatial
{
/** The constants the build (FastWindingNumber.cpp) and the queries (FastWindingQuery.cpp) share. */
namespace fwn
{
inline constexpr double InvFourPi = 0.07957747154594766788; // 1 / (4 pi)

// The symmetric index pairs (j, k) of the order-2 moments (Node::t2): diagonal first, then the off-diagonal ones,
// which the contraction counts twice (PairWeight).
inline constexpr int PairJ[6] = {0, 1, 2, 0, 0, 1};
inline constexpr int PairK[6] = {0, 1, 2, 1, 2, 2};
inline constexpr double PairWeight[6] = {1.0, 1.0, 1.0, 2.0, 2.0, 2.0};
} // namespace fwn

class FastWindingNumber
{
public:
    struct Options
    {
        double beta = 2.0;    // accuracy: a node is taken whole when the query is farther than beta times its radius
        int leafSize = 8;     // triangles per leaf
        int order = 2;        // 0, 1 or 2: the highest Taylor term used (the paper's results use 2)
        StopFlag stop = nullptr; // checked while building only (CheckStop): a stopped build throws Stopped
    };

    FastWindingNumber() = default;
    explicit FastWindingNumber(const Mesh& mesh, const Options& options);
    FastWindingNumber(const Mesh& mesh) : FastWindingNumber(mesh, Options()) {}

    void Build(const Mesh& mesh, const Options& options);

    /** The winding number at q (about 1 inside, 0 outside, anything for an open soup). */
    double Query(const Vec3& q) const;

    /** The exact O(m) sum, for verification. */
    double QueryExact(const Vec3& q) const;

    /** Distance from q to the nearest triangle, and that triangle and its barycentrics (tri -1 for an empty mesh). */
    double NearestDistance(const Vec3& q, int& outTri, double& outU, double& outV, double& outW, double maxDistance = 1e300) const;

    /** Winding number sign with the nearest distance: negative inside, positive outside. */
    double SignedDistance(const Vec3& q, double insideThreshold = 0.5) const;

    size_t NumTriangles() const { return tris.size(); }
    size_t NumNodes() const { return nodes.size(); }
    const Box& Bounds() const { return bounds; }
    bool Empty() const { return tris.empty(); }

    /** Counters a query adds to, for the gate's cost measurements (not thread-safe; only for single-threaded runs). */
    struct Stats
    {
        uint64_t farNodes = 0;
        uint64_t exactTris = 0;
    };
    double QueryCounted(const Vec3& q, Stats& stats) const;

private:
    struct Tri
    {
        Vec3 a, b, c;
        Vec3 centroid;
        Vec3 areaNormal; // area times the unit normal (half the cross product)
        int source = 0;  // the triangle's index in the mesh it was built from
    };
    struct Node
    {
        Box box;
        Vec3 center;               // area-weighted centre p
        double radius = 0.0;       // farthest triangle point from p
        Vec3 t0;                   // integral of n dA
        std::array<double, 9> t1{}; // integral of (x - p)_j n_i dA, [j * 3 + i]
        std::array<double, 18> t2{}; // integral of (x - p)_j (x - p)_k n_i dA, symmetric pair jk (6) times i (3)
        int left = -1, right = -1; // children; both -1 on a leaf
        int first = 0, count = 0;  // the leaf's triangles in order[]
    };

    int BuildNode(int first, int count, int depth);
    void Fit(Node& node) const;
    double EvalNode(const Node& node, const Vec3& q) const;
    double QueryNode(int nodeIndex, const Vec3& q, Stats* stats) const;

    Options options;
    std::vector<Tri> tris;
    std::vector<int> order;
    std::vector<Node> nodes;
    Box bounds;
};
} // namespace ewspatial
