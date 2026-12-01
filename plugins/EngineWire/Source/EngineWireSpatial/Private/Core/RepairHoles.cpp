// Copyright (c) 2025 EngineWire Contributors

#include "RepairInternal.h"

#include "manifold/polygon.h"

#include <cmath>
#include <exception>
#include <unordered_map>

namespace ewspatial
{
namespace repair
{
// Close holes: walk each boundary loop and triangulate it, reversed: by Liepa's dynamic programming, or for a very
// long loop by ear clipping in its best-fit plane.
bool CloseHoles(std::vector<Vec3>& positions, std::vector<WorkTri>& tris, std::vector<double>& pool, int numProps, int normalProp,
                const RepairOptions& options, RepairReport& report, ShellOutcome& outcome)
{
    std::unordered_map<uint64_t, int> count;
    for (const WorkTri& t : tris)
        for (int e = 0; e < 3; ++e) ++count[UEdge(t.v[e], t.v[(e + 1) % 3])];
    std::unordered_map<int32_t, std::vector<std::pair<int32_t, size_t>>> next; // a -> (b, tri)
    for (size_t i = 0; i < tris.size(); ++i)
        for (int e = 0; e < 3; ++e)
        {
            const int32_t a = tris[i].v[e], b = tris[i].v[(e + 1) % 3];
            if (count[UEdge(a, b)] == 1) next[a].push_back({b, i});
        }
    if (!next.empty() && !options.fillHoles)
    {
        outcome.reason = "the shell has holes and fillHoles is off";
        return false;
    }
    // Walk the boundary half-edges into loops. Where holes pinch at a vertex the walk passes it twice; each time
    // it returns to a vertex already on the path, the part since then is cut off as a simple loop of its own.
    std::vector<std::pair<std::vector<int32_t>, size_t>> loops;
    std::unordered_map<int32_t, size_t> cursor;
    auto takeEdge = [&](int32_t from, std::pair<int32_t, size_t>& edge) {
        auto it = next.find(from);
        if (it == next.end()) return false;
        size_t& k = cursor[from];
        if (k >= it->second.size()) return false;
        edge = it->second[k++];
        return true;
    };
    std::vector<int32_t> starts;
    for (const auto& kv : next) starts.push_back(kv.first);
    for (int32_t start : starts)
    {
        std::pair<int32_t, size_t> edge;
        while (takeEdge(start, edge))
        {
            std::vector<int32_t> path{start};
            std::unordered_map<int32_t, size_t> where{{start, 0}};
            int32_t v = edge.first;
            size_t tri = edge.second;
            for (;;)
            {
                auto seen = where.find(v);
                if (seen != where.end())
                {
                    const size_t from = seen->second;
                    std::vector<int32_t> sub(path.begin() + static_cast<std::ptrdiff_t>(from), path.end());
                    loops.push_back({sub, tri}); // tri: the face on the edge that closed it
                    for (size_t i = from + 1; i < path.size(); ++i) where.erase(path[i]);
                    path.resize(from + 1);
                    if (path.size() == 1 && v == start)
                    {
                        break; // back at the start with the loop closed
                    }
                }
                else
                {
                    where.emplace(v, path.size());
                    path.push_back(v);
                }
                if (!takeEdge(v, edge))
                {
                    outcome.reason = "a hole's boundary does not close";
                    return false;
                }
                tri = edge.second;
                v = edge.first;
            }
        }
    }
    std::vector<WorkTri> fills;
    // Attributes of a cap: the corner rows of a face that uses the vertex, the normal replaced by the cap's.
    std::unordered_map<int32_t, int64_t> rowOf;
    if (!next.empty())
        for (const WorkTri& t : tris)
            for (int c = 0; c < 3; ++c) rowOf.emplace(t.v[c], t.cp[c]);
    for (auto& entry : loops)
    {
        std::vector<int32_t>& loop = entry.first;
        const size_t adjTri = entry.second;
        if (loop.size() < 3)
        {
            outcome.reason = "a hole's boundary doubles back on itself";
            return false;
        }
        std::reverse(loop.begin(), loop.end());
        // Newell normal of the reversed loop (the cap's normal).
        Vec3 nrm;
        for (size_t i = 0; i < loop.size(); ++i)
        {
            const Vec3& p = positions[loop[i]];
            const Vec3& q = positions[loop[(i + 1) % loop.size()]];
            nrm.x += (p.y - q.y) * (p.z + q.z);
            nrm.y += (p.z - q.z) * (p.x + q.x);
            nrm.z += (p.x - q.x) * (p.y + q.y);
        }
        const double len = Length(nrm);
        if (!(len > 0.0) || loop.size() < 3)
        {
            outcome.reason = "a hole has no area to fill";
            return false;
        }
        nrm = nrm / len;
        std::vector<std::array<int, 3>> triangles;
        if (loop.size() <= 200)
        {
            // Loop edge i -> i+1 is the boundary half-edge loop[i+1] -> loop[i] of a mesh face.
            std::vector<Vec3> pts(loop.size()), across(loop.size());
            for (size_t i = 0; i < loop.size(); ++i)
            {
                pts[i] = positions[loop[i]];
                const int32_t from = loop[(i + 1) % loop.size()];
                Vec3 fn = nrm;
                const auto found = next.find(from);
                if (found != next.end())
                    for (const auto& edge : found->second)
                        if (edge.first == loop[i])
                        {
                            const WorkTri& t = tris[edge.second];
                            fn = Cross(positions[t.v[1]] - positions[t.v[0]], positions[t.v[2]] - positions[t.v[0]]);
                            const double l = Length(fn);
                            fn = l > 0.0 ? fn / l : nrm;
                        }
                across[i] = fn;
            }
            triangles = FillHoleLiepa(pts, across);
        }
        else
        {
            // A long loop: ear-clip it in its best-fit plane (Manifold's triangulator).
            const Vec3 helper = std::fabs(nrm.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
            Vec3 u = Cross(helper, nrm);
            u = u / Length(u);
            const Vec3 w = Cross(nrm, u);
            manifold::SimplePolygonIdx poly;
            for (size_t i = 0; i < loop.size(); ++i)
            {
                const Vec3& p = positions[loop[i]];
                poly.push_back({manifold::vec2(Dot(p, u), Dot(p, w)), static_cast<int>(i)});
            }
            try
            {
                for (const manifold::ivec3& t : manifold::TriangulateIdx({poly})) triangles.push_back({t[0], t[1], t[2]});
            }
            catch (const std::exception&)
            {
                triangles.clear();
            }
        }
        if (triangles.size() != loop.size() - 2)
        {
            outcome.reason = "a hole could not be triangulated";
            return false;
        }
        const int32_t group = tris[adjTri].group;
        for (const std::array<int, 3>& tri : triangles)
        {
            WorkTri f;
            f.group = group;
            f.closure = true;
            for (int c = 0; c < 3; ++c)
            {
                f.v[c] = loop[static_cast<size_t>(tri[c])];
                const int64_t row = static_cast<int64_t>(pool.size() / std::max(1, numProps));
                if (numProps > 0)
                {
                    const int64_t src = rowOf.count(f.v[c]) ? rowOf[f.v[c]] : 0;
                    for (int k = 0; k < numProps; ++k) pool.push_back(pool[static_cast<size_t>(src) * numProps + k]);
                    if (normalProp >= 0 && normalProp + 3 <= numProps)
                    {
                        pool[static_cast<size_t>(row) * numProps + normalProp] = nrm.x;
                        pool[static_cast<size_t>(row) * numProps + normalProp + 1] = nrm.y;
                        pool[static_cast<size_t>(row) * numProps + normalProp + 2] = nrm.z;
                    }
                }
                f.cp[c] = numProps > 0 ? row : 0;
            }
            fills.push_back(f);
        }
        ++report.holesFilled;
    }
    tris.insert(tris.end(), fills.begin(), fills.end());
    return true;
}
} // namespace repair
} // namespace ewspatial
