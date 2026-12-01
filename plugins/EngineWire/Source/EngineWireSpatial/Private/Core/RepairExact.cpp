// Copyright (c) 2025 EngineWire Contributors

#include "RepairInternal.h"

#include <cmath>
#include <numeric>
#include <unordered_map>

namespace ewspatial
{
namespace repair
{
bool ExactShell(std::vector<Vec3>& positions, std::vector<WorkTri> tris, std::vector<double>& pool, int numProps, int normalProp,
                const RepairOptions& options, RepairReport& report, ShellOutcome& outcome)
{
    // Non-manifold edges cannot be closed without choosing which faces pair up: leave them to the remesh.
    std::unordered_map<uint64_t, int> edgeCount;
    for (const WorkTri& t : tris)
        for (int e = 0; e < 3; ++e) ++edgeCount[UEdge(t.v[e], t.v[(e + 1) % 3])];
    for (const auto& kv : edgeCount)
        if (kv.second > 2)
        {
            outcome.reason = "an edge is shared by three or more faces";
            return false;
        }

    // Split each interior vertex where more than one closed fan of faces meets (two cones touching at their tips).
    // A vertex on a hole's boundary is left joined: its fans are separated only by the hole, which the fill closes.
    {
        std::unordered_map<int32_t, bool> onBoundary;
        for (const WorkTri& t : tris)
            for (int e = 0; e < 3; ++e)
                if (edgeCount[UEdge(t.v[e], t.v[(e + 1) % 3])] == 1) onBoundary[t.v[e]] = onBoundary[t.v[(e + 1) % 3]] = true;
        std::unordered_map<int32_t, std::vector<std::pair<size_t, int>>> around; // vertex -> (tri, corner)
        for (size_t i = 0; i < tris.size(); ++i)
            for (int c = 0; c < 3; ++c) around[tris[i].v[c]].push_back({i, c});
        for (auto& kv : around)
        {
            auto& uses = kv.second;
            if (uses.size() < 2 || onBoundary.count(kv.first)) continue;
            std::vector<int32_t> parent(uses.size());
            std::iota(parent.begin(), parent.end(), 0);
            auto find = [&](int32_t x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; };
            std::unordered_map<int32_t, int32_t> byOther;
            for (size_t u = 0; u < uses.size(); ++u)
            {
                const WorkTri& t = tris[uses[u].first];
                for (int c = 0; c < 3; ++c)
                {
                    if (c == uses[u].second) continue;
                    auto it = byOther.find(t.v[c]);
                    if (it == byOther.end()) byOther.emplace(t.v[c], static_cast<int32_t>(u));
                    else
                    {
                        const int32_t a = find(it->second), b = find(static_cast<int32_t>(u));
                        if (a != b) parent[std::max(a, b)] = std::min(a, b);
                    }
                }
            }
            std::unordered_map<int32_t, int32_t> fanVertex;
            for (size_t u = 0; u < uses.size(); ++u)
            {
                const int32_t root = find(static_cast<int32_t>(u));
                if (root == 0) continue; // the first fan keeps the vertex
                auto it = fanVertex.find(root);
                int32_t nv;
                if (it == fanVertex.end())
                {
                    nv = static_cast<int32_t>(positions.size());
                    positions.push_back(positions[kv.first]);
                    fanVertex.emplace(root, nv);
                    ++report.splitVertices;
                }
                else nv = it->second;
                tris[uses[u].first].v[uses[u].second] = nv;
            }
        }
    }

    // Orient: a breadth-first walk over the two-face edges, flipping each neighbour that walks the shared edge the
    // same way. A neighbour already placed that still disagrees means the surface has no consistent outside.
    {
        std::unordered_map<uint64_t, std::vector<size_t>> byEdge;
        for (size_t i = 0; i < tris.size(); ++i)
            for (int e = 0; e < 3; ++e) byEdge[UEdge(tris[i].v[e], tris[i].v[(e + 1) % 3])].push_back(i);
        std::vector<int8_t> state(tris.size(), 0); // 0 unvisited, 1 placed
        std::vector<size_t> queue;
        for (size_t seed = 0; seed < tris.size(); ++seed)
        {
            if (state[seed]) continue;
            state[seed] = 1;
            queue.clear();
            queue.push_back(seed);
            for (size_t qi = 0; qi < queue.size(); ++qi)
            {
                const size_t t = queue[qi];
                for (int e = 0; e < 3; ++e)
                {
                    const int32_t a = tris[t].v[e], b = tris[t].v[(e + 1) % 3];
                    const std::vector<size_t>& users = byEdge[UEdge(a, b)];
                    if (users.size() != 2) continue;
                    const size_t u = users[0] == t ? users[1] : users[0];
                    bool same = false; // u also walks a -> b
                    for (int f = 0; f < 3; ++f)
                        if (tris[u].v[f] == a && tris[u].v[(f + 1) % 3] == b) same = true;
                    if (!state[u])
                    {
                        if (same)
                        {
                            Flip(tris[u]);
                            ++report.flippedTriangles;
                        }
                        state[u] = 1;
                        queue.push_back(u);
                    }
                    else if (same)
                    {
                        outcome.reason = "the surface has no consistent outside (it is non-orientable)";
                        return false;
                    }
                }
            }
        }
    }

    if (!CloseHoles(positions, tris, pool, numProps, normalProp, options, report, outcome)) return false;

    // An outward shell has positive volume; one with none is a sheet.
    const double volume = SignedVolume(positions, tris);
    const double area = Area(positions, tris);
    if (!(std::fabs(volume) > 1e-7 * std::pow(std::max(area, 1e-300), 1.5)))
    {
        outcome.reason = "the shell encloses no volume (an open sheet)";
        return false;
    }
    if (volume < 0.0)
    {
        for (WorkTri& t : tris) Flip(t);
        report.flippedTriangles += tris.size();
    }

    AttributedMesh shell = Assemble(positions, tris, pool, numProps, normalProp);
    const ManifoldResult valid = ValidateManifold(shell);
    if (!valid.ok)
    {
        outcome.reason = std::string("Manifold refused the closed shell: ") + valid.error;
        return false;
    }
    if (options.checkSelfIntersections && !FindSelfIntersections(shell.AsMesh(), 1, options.parallelFor).empty())
    {
        outcome.reason = "two of its triangles pass through each other";
        return false;
    }
    outcome.ok = true;
    outcome.tier = "exact";
    outcome.mesh = std::move(shell);
    return true;
}
} // namespace repair
} // namespace ewspatial
