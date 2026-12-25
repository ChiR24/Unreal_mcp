// Copyright (c) 2025 EngineWire Contributors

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
void SerialFor(size_t n, const std::function<void(size_t)>& body)
{
    for (size_t i = 0; i < n; ++i) body(i);
}

namespace
{
uint64_t EdgeKey(int32_t a, int32_t b)
{
    const uint32_t lo = static_cast<uint32_t>(std::min(a, b)), hi = static_cast<uint32_t>(std::max(a, b));
    return (static_cast<uint64_t>(lo) << 32) | hi;
}

struct UnionFind
{
    std::vector<int32_t> parent;
    explicit UnionFind(size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    int32_t Find(int32_t x)
    {
        while (parent[x] != x)
        {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }
    void Union(int32_t a, int32_t b)
    {
        a = Find(a);
        b = Find(b);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
    }
};
} // namespace


TopologyReport AnalyzeTopology(const Mesh& input, double weldTolerance, bool checkSelfIntersections, const ParallelForFn& parallelFor, StopFlag stop)
{
    Mesh mesh;
    std::vector<int32_t> remap;
    if (weldTolerance < 0.0)
    {
        // The mesh's own vertex indices, as Manifold sees them.
        mesh.positions = input.positions;
        remap.resize(input.positions.size());
        std::iota(remap.begin(), remap.end(), 0);
    }
    else remap = WeldPositions(input.positions, weldTolerance, mesh.positions, stop);
    mesh.indices.reserve(input.indices.size());
    for (int32_t i : input.indices) mesh.indices.push_back(i >= 0 && static_cast<size_t>(i) < remap.size() ? remap[i] : -1);

    TopologyReport r;
    r.vertices = mesh.positions.size();
    r.triangles = mesh.NumTris();

    struct EdgeUse { int32_t count = 0; int32_t forward = 0; int32_t firstTri = -1; };
    std::unordered_map<uint64_t, EdgeUse> edges;
    edges.reserve(r.triangles * 2);
    struct TriKeyHash { size_t operator()(const std::array<int32_t, 3>& k) const { return (static_cast<size_t>(k[0]) * 73856093u) ^ (static_cast<size_t>(k[1]) * 19349663u) ^ (static_cast<size_t>(k[2]) * 83492791u); } };
    std::unordered_map<std::array<int32_t, 3>, int32_t, TriKeyHash> triSeen;
    std::vector<bool> usable(r.triangles, true);
    for (size_t t = 0; t < r.triangles; ++t)
    {
        if (t % 65536 == 0) CheckStop(stop);
        const int32_t a = mesh.indices[t * 3], b = mesh.indices[t * 3 + 1], c = mesh.indices[t * 3 + 2];
        if (a < 0 || b < 0 || c < 0 || a == b || b == c || c == a)
        {
            ++r.degenerateTriangles;
            usable[t] = false;
            continue;
        }
        std::array<int32_t, 3> k{a, b, c};
        std::sort(k.begin(), k.end());
        if (!triSeen.emplace(k, static_cast<int32_t>(t)).second)
        {
            ++r.duplicateTriangles;
            usable[t] = false;
            continue;
        }
        const Vec3 pa = mesh.positions[a], pb = mesh.positions[b], pc = mesh.positions[c];
        const double twiceArea = Length(Cross(pb - pa, pc - pa));
        r.area += twiceArea * 0.5;
        // Three distinct corners on (nearly) one line: a sliver whose height is under 1e-9 of its longest edge. It still
        // joins its edges to its neighbours, so the surface stays closed through it; it is counted on its own.
        const double longest = std::max({Length(pb - pa), Length(pc - pb), Length(pa - pc)});
        if (twiceArea <= 1e-9 * longest * longest)
        {
            ++r.zeroAreaTriangles;
        }
        r.volume += Dot(pa, Cross(pb, pc)) / 6.0;
        const int32_t v[3] = {a, b, c};
        for (int e = 0; e < 3; ++e)
        {
            const int32_t from = v[e], to = v[(e + 1) % 3];
            EdgeUse& use = edges[EdgeKey(from, to)];
            ++use.count;
            if (from < to) ++use.forward;
            if (use.firstTri < 0) use.firstTri = static_cast<int32_t>(t);
        }
    }
    r.edges = edges.size();
    UnionFind boundaryVerts(mesh.positions.size());
    std::vector<bool> onBoundary(mesh.positions.size(), false);
    for (const auto& kv : edges)
    {
        const EdgeUse& use = kv.second;
        if (use.count == 1)
        {
            ++r.boundaryEdges;
            const int32_t lo = static_cast<int32_t>(kv.first >> 32), hi = static_cast<int32_t>(kv.first & 0xffffffffu);
            boundaryVerts.Union(lo, hi);
            onBoundary[lo] = onBoundary[hi] = true;
        }
        else if (use.count > 2) ++r.nonManifoldEdges;
        else if (use.forward != 1) ++r.inconsistentEdges;
    }
    {
        std::vector<bool> rootSeen(mesh.positions.size(), false);
        for (size_t v = 0; v < mesh.positions.size(); ++v)
            if (onBoundary[v])
            {
                const int32_t root = boundaryVerts.Find(static_cast<int32_t>(v));
                if (!rootSeen[root]) { rootSeen[root] = true; ++r.boundaryLoops; }
            }
    }

    // Shells, and the fans round each vertex (a vertex where two cones touch is not manifold).
    CheckStop(stop);
    UnionFind shells(r.triangles);
    std::vector<std::vector<int32_t>> vertTris(mesh.positions.size());
    for (size_t t = 0; t < r.triangles; ++t)
    {
        if (!usable[t]) continue;
        for (int c = 0; c < 3; ++c) vertTris[mesh.indices[t * 3 + c]].push_back(static_cast<int32_t>(t));
    }
    {
        std::unordered_map<uint64_t, int32_t> firstOnEdge;
        firstOnEdge.reserve(edges.size());
        for (size_t t = 0; t < r.triangles; ++t)
        {
            if (!usable[t]) continue;
            for (int e = 0; e < 3; ++e)
            {
                const uint64_t k = EdgeKey(mesh.indices[t * 3 + e], mesh.indices[t * 3 + (e + 1) % 3]);
                auto it = firstOnEdge.find(k);
                if (it == firstOnEdge.end()) firstOnEdge.emplace(k, static_cast<int32_t>(t));
                else shells.Union(it->second, static_cast<int32_t>(t));
            }
        }
    }
    {
        std::vector<bool> rootSeen(r.triangles, false);
        for (size_t t = 0; t < r.triangles; ++t)
        {
            if (!usable[t]) continue;
            const int32_t root = shells.Find(static_cast<int32_t>(t));
            if (!rootSeen[root]) { rootSeen[root] = true; ++r.components; }
        }
    }
    for (size_t v = 0; v < vertTris.size(); ++v)
    {
        if (v % 65536 == 0) CheckStop(stop);
        const std::vector<int32_t>& around = vertTris[v];
        if (around.size() < 2) continue;
        // Fans: triangles round v joined when they share an edge from v.
        std::vector<int32_t> parent(around.size());
        std::iota(parent.begin(), parent.end(), 0);
        auto find = [&](int32_t x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; };
        std::unordered_map<int32_t, int32_t> byOther;
        for (size_t i = 0; i < around.size(); ++i)
        {
            const int32_t t = around[i];
            for (int c = 0; c < 3; ++c)
            {
                const int32_t other = mesh.indices[static_cast<size_t>(t) * 3 + c];
                if (other == static_cast<int32_t>(v)) continue;
                auto it = byOther.find(other);
                if (it == byOther.end()) byOther.emplace(other, static_cast<int32_t>(i));
                else
                {
                    const int32_t a = find(it->second), b = find(static_cast<int32_t>(i));
                    if (a != b) parent[std::max(a, b)] = std::min(a, b);
                }
            }
        }
        size_t fans = 0;
        for (size_t i = 0; i < around.size(); ++i)
            if (find(static_cast<int32_t>(i)) == static_cast<int32_t>(i)) ++fans;
        if (fans > 1) ++r.nonManifoldVertices;
    }

    r.closed = r.boundaryEdges == 0 && r.nonManifoldEdges == 0 && r.components > 0 && r.area > 0.0;
    r.oriented = r.inconsistentEdges == 0;
    if (r.closed)
    {
        size_t usedVerts = 0;
        for (const auto& around : vertTris) if (!around.empty()) ++usedVerts;
        size_t faces = 0;
        for (size_t t = 0; t < r.triangles; ++t) if (usable[t]) ++faces;
        const long long chi = static_cast<long long>(usedVerts) - static_cast<long long>(r.edges) + static_cast<long long>(faces);
        r.genus = static_cast<int>((2 * static_cast<long long>(r.components) - chi) / 2);
    }
    CheckStop(stop);
    if (checkSelfIntersections)
    {
        Mesh clean;
        clean.positions = mesh.positions;
        for (size_t t = 0; t < r.triangles; ++t)
            if (usable[t]) clean.indices.insert(clean.indices.end(), {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]});
        r.selfIntersections = FindSelfIntersections(clean, 100000, parallelFor, stop, weldTolerance).size();
        r.selfIntersectionsChecked = true;
    }
    return r;
}
} // namespace ewspatial
