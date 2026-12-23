// Copyright (c) 2025 EngineWire Contributors

// Pairs of crossing triangles: a box tree over the triangles, each pair of overlapping boxes tested exactly
// (TriangleOverlap.cpp).

#include "MeshTopology.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <numeric>
#include <unordered_map>


namespace ewspatial
{
namespace
{
/** A bounding volume tree over triangle boxes, for the pair sweep. Its build checks stop at every node of 4096 or more
 *  boxes and every 1024 nodes, and a query every 1024 nodes it visits and every 1024 boxes of a leaf (a node whose boxes
 *  all have one centre stays a leaf, however many it holds) (see CheckStop). */
struct BoxTree
{
    struct Node
    {
        Box box;
        int left = -1, right = -1, first = 0, count = 0;
    };
    std::vector<Node> nodes;
    std::vector<int32_t> order;
    const std::vector<Box>* boxes = nullptr;
    StopFlag stop = nullptr;

    void Build(const std::vector<Box>& inBoxes, StopFlag inStop)
    {
        boxes = &inBoxes;
        stop = inStop;
        order.resize(inBoxes.size());
        std::iota(order.begin(), order.end(), 0);
        nodes.clear();
        if (!inBoxes.empty()) BuildNode(0, static_cast<int>(inBoxes.size()));
    }
    int BuildNode(int first, int count)
    {
        const int index = static_cast<int>(nodes.size());
        if (count >= 4096 || (index & 1023) == 0) CheckStop(stop);
        nodes.emplace_back();
        Box box, centers;
        for (int i = first; i < first + count; ++i)
        {
            box.Add((*boxes)[order[i]]);
            centers.Add((*boxes)[order[i]].Center());
        }
        nodes[index].box = box;
        nodes[index].first = first;
        nodes[index].count = count;
        if (count <= 8) return index;
        const Vec3 size = centers.Size();
        const int axis = (size.x >= size.y && size.x >= size.z) ? 0 : (size.y >= size.z ? 1 : 2);
        if (!(size[axis] > 0.0)) return index;
        const int mid = first + count / 2;
        std::nth_element(order.begin() + first, order.begin() + mid, order.begin() + first + count,
                         [&](int32_t l, int32_t r) { return (*boxes)[l].Center()[axis] < (*boxes)[r].Center()[axis]; });
        const int l = BuildNode(first, mid - first);
        const int r = BuildNode(mid, first + count - mid);
        nodes[index].left = l;
        nodes[index].right = r;
        return index;
    }
    template <typename Fn>
    void Overlapping(const Box& query, Fn&& fn) const
    {
        if (nodes.empty()) return;
        int stack[128];
        int top = 0;
        stack[top++] = 0;
        for (size_t visited = 1; top > 0; ++visited)
        {
            if ((visited & 1023) == 0) CheckStop(stop);
            const Node& n = nodes[stack[--top]];
            if (n.box.min.x > query.max.x || n.box.max.x < query.min.x || n.box.min.y > query.max.y ||
                n.box.max.y < query.min.y || n.box.min.z > query.max.z || n.box.max.z < query.min.z)
                continue;
            if (n.left < 0)
            {
                for (int i = n.first; i < n.first + n.count; ++i)
                {
                    if (((i - n.first) & 1023) == 1023) CheckStop(stop);
                    fn(order[i]);
                }
                continue;
            }
            stack[top++] = n.left;
            stack[top++] = n.right;
        }
    }
};

/**
 * Whether two triangles that cross exactly still cross when each is eroded by epsilon (its edges moved inward, about its
 * incentre): a crossing within the kernel's precision, such as a sliver Manifold leaves along a face it lies in, is a
 * touch, as Manifold itself counts it. A triangle thinner than epsilon erodes to nothing.
 */
bool CrossBeyond(const Mesh& mesh, size_t a, size_t b, double epsilon)
{
    Vec3 p[2][3];
    const size_t tris[2] = {a, b};
    for (int k = 0; k < 2; ++k)
    {
        const Vec3 v0 = mesh.V(tris[k], 0), v1 = mesh.V(tris[k], 1), v2 = mesh.V(tris[k], 2);
        const double l0 = Length(v2 - v1), l1 = Length(v0 - v2), l2 = Length(v1 - v0);
        const double perimeter = l0 + l1 + l2;
        const double inradius = perimeter > 0.0 ? Length(Cross(v1 - v0, v2 - v0)) / perimeter : 0.0;
        if (!(inradius > epsilon)) return false;
        const Vec3 incentre = (v0 * l0 + v1 * l1 + v2 * l2) / perimeter;
        const double s = 1.0 - epsilon / inradius;
        p[k][0] = incentre + (v0 - incentre) * s;
        p[k][1] = incentre + (v1 - incentre) * s;
        p[k][2] = incentre + (v2 - incentre) * s;
    }
    return TrianglesIntersect(p[0][0], p[0][1], p[0][2], p[1][0], p[1][1], p[1][2]);
}
} // namespace

std::vector<std::pair<int32_t, int32_t>> FindSelfIntersections(const Mesh& mesh, size_t maxPairs, const ParallelForFn& parallelFor, StopFlag stop, double depth)
{
    CheckStop(stop);
    const size_t n = mesh.NumTris();
    std::vector<Box> boxes(n);
    for (size_t t = 0; t < n; ++t)
    {
        if ((t & 65535) == 0) CheckStop(stop);
        Box b;
        for (int c = 0; c < 3; ++c) b.Add(mesh.V(t, c));
        boxes[t] = b;
    }
    CheckStop(stop);
    BoxTree tree;
    tree.Build(boxes, stop);
    CheckStop(stop);
    double scale = 0.0;
    for (const Vec3& p : mesh.positions) scale = std::max(scale, std::max(std::fabs(p.x), std::max(std::fabs(p.y), std::fabs(p.z))));
    const double epsilon = std::max(depth, 1e-12 * scale); // at least Manifold's precision (kPrecision of the largest coordinate)
    std::vector<std::pair<int32_t, int32_t>> pairs;
    std::mutex lock;
    std::atomic<size_t> found{0};
    parallelFor(n, [&](size_t t) {
        CheckStop(stop);
        if (found.load(std::memory_order_relaxed) >= maxPairs) return;
        const int32_t* ti = &mesh.indices[t * 3];
        tree.Overlapping(boxes[t], [&](int32_t o) {
            if (static_cast<size_t>(o) <= t) return;
            const int32_t* oi = &mesh.indices[static_cast<size_t>(o) * 3];
            // Neighbours share a corner, by index or by position (a vertex split where two fans meet): their contact
            // is the mesh's own.
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b)
                {
                    if (ti[a] == oi[b]) return;
                    const Vec3& pa = mesh.positions[static_cast<size_t>(ti[a])];
                    const Vec3& pb = mesh.positions[static_cast<size_t>(oi[b])];
                    if (pa.x == pb.x && pa.y == pb.y && pa.z == pb.z) return;
                }
            if (TrianglesIntersect(mesh.V(t, 0), mesh.V(t, 1), mesh.V(t, 2), mesh.V(o, 0), mesh.V(o, 1), mesh.V(o, 2)) &&
                CrossBeyond(mesh, t, o, epsilon))
            {
                if (found.fetch_add(1) < maxPairs)
                {
                    std::lock_guard<std::mutex> guard(lock);
                    pairs.emplace_back(static_cast<int32_t>(t), o);
                }
            }
        });
    });
    std::sort(pairs.begin(), pairs.end());
    if (pairs.size() > maxPairs) pairs.resize(maxPairs);
    return pairs;
}

} // namespace ewspatial
