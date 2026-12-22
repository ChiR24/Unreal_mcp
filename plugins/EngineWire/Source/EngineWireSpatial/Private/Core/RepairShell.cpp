// Copyright (c) 2025 EngineWire Contributors

#include "RepairInternal.h"

#include <cmath>
#include <map>
#include <numeric>
#include <unordered_map>

namespace ewspatial
{
namespace repair
{
AttributedMesh Assemble(const std::vector<Vec3>& positions, const std::vector<WorkTri>& tris, const std::vector<double>& pool,
                        int numProps, int normalProp)
{
    AttributedMesh m;
    m.numCornerProps = numProps;
    m.normalProp = normalProp;
    std::unordered_map<int32_t, int32_t> remap;
    for (const WorkTri& t : tris)
    {
        for (int c = 0; c < 3; ++c)
        {
            auto it = remap.find(t.v[c]);
            int32_t id;
            if (it == remap.end())
            {
                id = static_cast<int32_t>(m.positions.size());
                remap.emplace(t.v[c], id);
                m.positions.push_back(positions[t.v[c]]);
            }
            else id = it->second;
            m.indices.push_back(id);
            for (int k = 0; k < numProps; ++k) m.cornerProps.push_back(pool[static_cast<size_t>(t.cp[c]) * numProps + k]);
        }
        m.triGroup.push_back(t.group);
        m.triClosure.push_back(t.closure ? 1 : 0);
    }
    return m;
}

double SignedVolume(const std::vector<Vec3>& p, const std::vector<WorkTri>& tris)
{
    double v = 0.0;
    for (const WorkTri& t : tris) v += Dot(p[t.v[0]], Cross(p[t.v[1]], p[t.v[2]])) / 6.0;
    return v;
}

double Area(const std::vector<Vec3>& p, const std::vector<WorkTri>& tris)
{
    double a = 0.0;
    for (const WorkTri& t : tris) a += Length(Cross(p[t.v[1]] - p[t.v[0]], p[t.v[2]] - p[t.v[0]])) * 0.5;
    return a;
}

std::vector<std::array<int, 3>> FillHoleLiepa(const std::vector<Vec3>& p, const std::vector<Vec3>& boundaryNormal)
{
    const int n = static_cast<int>(p.size());
    std::vector<std::array<int, 3>> out;
    if (n < 3) return out;
    if (n == 3)
    {
        out.push_back({0, 1, 2});
        return out;
    }
    struct Weight
    {
        double angle = 0.0;
        double area = 0.0;
    };
    auto better = [](const Weight& a, const Weight& b) {
        if (a.angle < b.angle - 1e-9) return true;
        if (a.angle > b.angle + 1e-9) return false;
        return a.area < b.area;
    };
    const size_t N = static_cast<size_t>(n);
    std::vector<Weight> W(N * N);
    std::vector<int> lambda(N * N, -1);
    std::vector<Vec3> normal(N * N);
    auto at = [N](int i, int k) { return static_cast<size_t>(i) * N + static_cast<size_t>(k); };
    auto angleBetween = [](const Vec3& a, const Vec3& b) {
        return std::acos(std::max(-1.0, std::min(1.0, Dot(a, b))));
    };
    for (int len = 2; len < n; ++len)
        for (int i = 0; i + len < n; ++i)
        {
            const int k = i + len;
            Weight best{1e300, 1e300};
            int bestM = -1;
            Vec3 bestN;
            for (int m = i + 1; m < k; ++m)
            {
                Vec3 tn = Cross(p[m] - p[i], p[k] - p[i]);
                const double twiceArea = Length(tn);
                // A triangle of (nearly) collinear corners has no normal and no area: it would win every tie on area
                // and lie flat over its neighbours, so it ranks worst (Liepa's weight is undefined for it).
                const double longest2 = std::max(LengthSq(p[m] - p[i]), std::max(LengthSq(p[k] - p[i]), LengthSq(p[k] - p[m])));
                const bool degenerate = !(twiceArea > 1e-9 * longest2);
                if (twiceArea > 0.0) tn = tn / twiceArea;
                const Vec3 across1 = m == i + 1 ? boundaryNormal[i] : normal[at(i, m)];
                const Vec3 across2 = k == m + 1 ? boundaryNormal[m] : normal[at(m, k)];
                double angle = std::max(W[at(i, m)].angle, W[at(m, k)].angle);
                angle = std::max(angle, std::max(angleBetween(tn, across1), angleBetween(tn, across2)));
                if (degenerate) angle = 4.0; // past pi: worse than any real fold
                if (i == 0 && k == n - 1) angle = std::max(angle, angleBetween(tn, boundaryNormal[n - 1]));
                const Weight w{angle, W[at(i, m)].area + W[at(m, k)].area + 0.5 * twiceArea};
                if (bestM < 0 || better(w, best))
                {
                    best = w;
                    bestM = m;
                    bestN = tn;
                }
            }
            W[at(i, k)] = best;
            lambda[at(i, k)] = bestM;
            normal[at(i, k)] = bestN;
        }
    std::vector<std::pair<int, int>> stack{{0, n - 1}};
    while (!stack.empty())
    {
        const auto [i, k] = stack.back();
        stack.pop_back();
        if (k - i < 2) continue;
        const int m = lambda[at(i, k)];
        out.push_back({i, m, k});
        stack.push_back({i, m});
        stack.push_back({m, k});
    }
    return out;
}

void Prepare(const AttributedMesh& input, double tolerance, WorkMesh& work, RepairReport& report)
{
    // Weld, then drop degenerate and repeated triangles.
    std::vector<Vec3>& positions = work.positions;
    std::vector<WorkTri>& tris = work.tris;
    work.numProps = input.numCornerProps;
    work.normalProp = input.normalProp;
    work.pool = input.cornerProps;
    const std::vector<int32_t> remap = WeldPositions(input.positions, tolerance, positions);
    report.weldedVertices = input.positions.size() - positions.size();
    tris.reserve(input.NumTris());
    for (size_t t = 0; t < input.NumTris(); ++t)
    {
        WorkTri w;
        bool bad = false;
        for (int c = 0; c < 3; ++c)
        {
            const int32_t i = input.indices[t * 3 + c];
            if (i < 0 || static_cast<size_t>(i) >= remap.size()) { bad = true; break; }
            w.v[c] = remap[i];
            w.cp[c] = static_cast<int64_t>(t * 3 + c);
        }
        if (bad || w.v[0] == w.v[1] || w.v[1] == w.v[2] || w.v[2] == w.v[0])
        {
            ++report.removedDegenerate;
            continue;
        }
        w.group = input.Group(t);
        tris.push_back(w);
    }
    {
        // Same corners: same-winding copies are repeats; a front and back pair is a sheet of no thickness and goes too.
        std::map<std::array<int32_t, 3>, std::vector<size_t>> seen;
        for (size_t i = 0; i < tris.size(); ++i)
        {
            std::array<int32_t, 3> k{tris[i].v[0], tris[i].v[1], tris[i].v[2]};
            std::sort(k.begin(), k.end());
            seen[k].push_back(i);
        }
        std::vector<bool> drop(tris.size(), false);
        for (auto& kv : seen)
        {
            if (kv.second.size() < 2) continue;
            std::vector<size_t> pos, neg;
            const WorkTri& ref = tris[kv.second[0]];
            for (size_t i : kv.second)
            {
                const WorkTri& t = tris[i];
                bool sameWinding = false;
                for (int r = 0; r < 3; ++r)
                    if (t.v[r] == ref.v[0] && t.v[(r + 1) % 3] == ref.v[1]) sameWinding = true;
                (sameWinding ? pos : neg).push_back(i);
            }
            const size_t pairs = std::min(pos.size(), neg.size());
            for (size_t i = 0; i < pairs; ++i) { drop[pos[i]] = drop[neg[i]] = true; }
            for (size_t i = pairs + 1; i < pos.size(); ++i) drop[pos[i]] = true;
            for (size_t i = pairs + 1; i < neg.size(); ++i) drop[neg[i]] = true;
        }
        std::vector<WorkTri> kept;
        kept.reserve(tris.size());
        for (size_t i = 0; i < tris.size(); ++i)
        {
            if (drop[i]) ++report.removedDuplicate;
            else kept.push_back(tris[i]);
        }
        tris.swap(kept);
    }
}

std::vector<std::vector<WorkTri>> SplitShells(const WorkMesh& work)
{
    std::vector<int32_t> parent(work.positions.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](int32_t x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; };
    for (const WorkTri& t : work.tris)
        for (int c = 1; c < 3; ++c)
        {
            const int32_t a = find(t.v[0]), b = find(t.v[c]);
            if (a != b) parent[std::max(a, b)] = std::min(a, b);
        }
    std::map<int32_t, std::vector<WorkTri>> byRoot;
    for (const WorkTri& t : work.tris) byRoot[find(t.v[0])].push_back(t);
    std::vector<std::vector<WorkTri>> out;
    for (auto& kv : byRoot) out.push_back(std::move(kv.second));
    return out;
}

bool UnionWithin(const std::vector<AttributedMesh>& shells, size_t maxTriangles, const ParallelForFn& parallelFor, AttributedMesh& output,
                 std::string& errorCode, std::string& error)
{
    Mesh all;
    for (const AttributedMesh& m : shells)
    {
        const int32_t base = static_cast<int32_t>(all.positions.size());
        all.positions.insert(all.positions.end(), m.positions.begin(), m.positions.end());
        for (int32_t i : m.indices) all.indices.push_back(base + i);
    }
    const size_t in = all.NumTris();
    const size_t room = in <= maxTriangles ? (maxTriangles - in) / 12 : 0;
    const size_t crossing = in <= maxTriangles ? FindSelfIntersections(all, room + 1, parallelFor).size() : 0;
    errorCode = "RESULT_TOO_LARGE";
    if (in > maxTriangles || crossing > room)
    {
        error = "the repaired shells have " + std::to_string(in) + " triangles" +
                (in > maxTriangles ? std::string() : " and cross in more than " + std::to_string(room) + " pairs of them") +
                ": their union could have more than maxOutputTriangles (" + std::to_string(maxTriangles) + ")";
        return false;
    }
    std::vector<BoolOperand> operands;
    for (const AttributedMesh& m : shells) operands.push_back({&m, BoolOp::Union});
    ManifoldResult joined = Boolean(operands);
    if (joined.ok && joined.mesh.NumTris() > maxTriangles)
    {
        error = "the union of the repaired shells has " + std::to_string(joined.mesh.NumTris()) + " triangles, more than maxOutputTriangles (" +
                std::to_string(maxTriangles) + ")";
        return false;
    }
    errorCode = joined.ok ? "" : "UNION_FAILED";
    error = joined.ok ? "" : "the repaired shells could not be unioned: " + joined.error;
    if (joined.ok) output = std::move(joined.mesh);
    return joined.ok;
}

} // namespace repair
} // namespace ewspatial
