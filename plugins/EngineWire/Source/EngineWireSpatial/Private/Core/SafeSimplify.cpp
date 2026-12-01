// Copyright (c) 2025 EngineWire Contributors

#include "SafeSimplify.h"

#include "MeshTopology.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <cmath>
#include <queue>
#include <unordered_map>

namespace ewspatial
{
namespace
{
/** The symmetric 4x4 quadric of squared distances to a set of planes, upper triangle. */
struct Quadric
{
    std::array<double, 10> q{};
    void AddPlane(const Vec3& n, double d)
    {
        const double p[4] = {n.x, n.y, n.z, d};
        int k = 0;
        for (int i = 0; i < 4; ++i)
            for (int j = i; j < 4; ++j) q[k++] += p[i] * p[j];
    }
    Quadric operator+(const Quadric& o) const
    {
        Quadric r;
        for (int i = 0; i < 10; ++i) r.q[i] = q[i] + o.q[i];
        return r;
    }
    double Error(const Vec3& v) const
    {
        const double x = v.x, y = v.y, z = v.z;
        return q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z +
               2 * q[6] * y + q[7] * z * z + 2 * q[8] * z + q[9];
    }
};

struct Candidate
{
    double cost;
    int32_t from, to; // from collapses onto to
    uint32_t stampFrom, stampTo;
    bool operator<(const Candidate& o) const { return cost > o.cost; }
};

/** Triangles by grid cell; a moved triangle is added again and stale entries are filtered by box at query time. */
struct TriangleGrid
{
    double cell = 1.0;
    std::unordered_map<uint64_t, std::vector<int32_t>> cells;
    static uint64_t Key(int64_t x, int64_t y, int64_t z)
    {
        return (static_cast<uint64_t>(x & 0x1fffff) << 42) | (static_cast<uint64_t>(y & 0x1fffff) << 21) |
               static_cast<uint64_t>(z & 0x1fffff);
    }
    template <typename Fn>
    void ForCells(const Box& b, Fn&& fn) const
    {
        const int64_t x0 = static_cast<int64_t>(std::floor(b.min.x / cell)), x1 = static_cast<int64_t>(std::floor(b.max.x / cell));
        const int64_t y0 = static_cast<int64_t>(std::floor(b.min.y / cell)), y1 = static_cast<int64_t>(std::floor(b.max.y / cell));
        const int64_t z0 = static_cast<int64_t>(std::floor(b.min.z / cell)), z1 = static_cast<int64_t>(std::floor(b.max.z / cell));
        for (int64_t x = x0; x <= x1; ++x)
            for (int64_t y = y0; y <= y1; ++y)
                for (int64_t z = z0; z <= z1; ++z) fn(Key(x, y, z));
    }
    void Insert(int32_t tri, const Box& b)
    {
        ForCells(b, [&](uint64_t k) { cells[k].push_back(tri); });
    }
};

Box TriBox(const Vec3& a, const Vec3& b, const Vec3& c)
{
    Box box;
    for (const Vec3* p : {&a, &b, &c}) box.Add(*p);
    return box;
}

bool BoxesTouch(const Box& a, const Box& b)
{
    return !(a.min.x > b.max.x || a.max.x < b.min.x || a.min.y > b.max.y || a.max.y < b.min.y || a.min.z > b.max.z ||
             a.max.z < b.min.z);
}
} // namespace

SimplifyStats SimplifyWithoutCrossing(Mesh& mesh, double tolerance)
{
    SimplifyStats stats;
    const size_t numTris = mesh.NumTris();
    const size_t numVerts = mesh.positions.size();
    if (numTris < 8 || !(tolerance > 0.0)) return stats;
    std::vector<int32_t>& idx = mesh.indices;
    std::vector<Vec3>& pos = mesh.positions;
    std::vector<std::vector<int32_t>> vertTris(numVerts);
    std::vector<Quadric> quadric(numVerts);
    std::vector<char> triAlive(numTris, 1);
    std::vector<uint32_t> stamp(numVerts, 0);
    std::vector<Box> triBox(numTris);
    double edgeSum = 0.0;
    for (size_t t = 0; t < numTris; ++t)
    {
        const Vec3 a = pos[idx[t * 3]], b = pos[idx[t * 3 + 1]], c = pos[idx[t * 3 + 2]];
        Vec3 n = Cross(b - a, c - a);
        const double len = Length(n);
        if (len > 0.0) n = n / len;
        for (int k = 0; k < 3; ++k)
        {
            vertTris[idx[t * 3 + k]].push_back(static_cast<int32_t>(t));
            quadric[idx[t * 3 + k]].AddPlane(n, -Dot(n, a));
        }
        triBox[t] = TriBox(a, b, c);
        edgeSum += Length(b - a) + Length(c - b) + Length(a - c);
    }
    TriangleGrid grid;
    grid.cell = std::max(edgeSum / (3.0 * numTris), 1e-9) * 2.0;
    for (size_t t = 0; t < numTris; ++t) grid.Insert(static_cast<int32_t>(t), triBox[t]);

    const double limit = tolerance * tolerance;
    std::priority_queue<Candidate> heap;
    auto push = [&](int32_t a, int32_t b) {
        const Quadric q = quadric[a] + quadric[b];
        const double toB = q.Error(pos[b]), toA = q.Error(pos[a]);
        if (toB <= toA && toB <= limit) heap.push({toB, a, b, stamp[a], stamp[b]});
        else if (toA <= limit) heap.push({toA, b, a, stamp[b], stamp[a]});
    };
    for (size_t t = 0; t < numTris; ++t)
        for (int k = 0; k < 3; ++k)
        {
            const int32_t a = idx[t * 3 + k], b = idx[t * 3 + (k + 1) % 3];
            if (a < b) push(a, b);
        }

    std::vector<uint32_t> seen(numTris, 0);
    uint32_t visit = 0;
    std::vector<int32_t> ringFrom, ringTo, kept;
    while (!heap.empty())
    {
        const Candidate c = heap.top();
        heap.pop();
        const int32_t v = c.from, u = c.to;
        if (vertTris[v].empty() || vertTris[u].empty() || stamp[v] != c.stampFrom || stamp[u] != c.stampTo) continue;
        // Link condition: u and v share exactly the two vertices opposite their edge.
        auto neighbours = [&](int32_t x, std::vector<int32_t>& out) {
            out.clear();
            for (int32_t t : vertTris[x])
                for (int k = 0; k < 3; ++k)
                    if (idx[t * 3 + k] != x) out.push_back(idx[t * 3 + k]);
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
        };
        neighbours(v, ringFrom);
        neighbours(u, ringTo);
        if (!std::binary_search(ringFrom.begin(), ringFrom.end(), u)) continue;
        size_t common = 0;
        for (int32_t x : ringFrom) common += std::binary_search(ringTo.begin(), ringTo.end(), x) ? 1 : 0;
        size_t shared = 0;
        for (int32_t t : vertTris[v])
            for (int k = 0; k < 3; ++k) shared += idx[t * 3 + k] == u ? 1 : 0;
        if (common != 2 || shared != 2 || ringFrom.size() <= 3 || ringTo.size() <= 3) continue;

        // The triangles that move with v: none may turn over, flatten, or cross another triangle.
        bool ok = true;
        kept.clear();
        for (int32_t t : vertTris[v])
        {
            int32_t corner[3] = {idx[t * 3], idx[t * 3 + 1], idx[t * 3 + 2]};
            if (corner[0] == u || corner[1] == u || corner[2] == u) continue;
            const Vec3 oldN = Cross(pos[corner[1]] - pos[corner[0]], pos[corner[2]] - pos[corner[0]]);
            for (int32_t& k : corner) if (k == v) k = u;
            const Vec3 a = pos[corner[0]], b = pos[corner[1]], cc = pos[corner[2]];
            const Vec3 newN = Cross(b - a, cc - a);
            const double ln = Length(newN), lo = Length(oldN);
            const double scale = std::max(LengthSq(b - a), std::max(LengthSq(cc - b), LengthSq(a - cc)));
            ok = ln > 1e-8 * scale && Dot(newN, oldN) >= 0.5 * ln * lo;
            if (!ok) { ++stats.rejectedShape; break; }
            kept.push_back(t);
        }
        for (size_t i = 0; ok && i < kept.size(); ++i)
        {
            const int32_t t = kept[i];
            Vec3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = pos[idx[t * 3 + k] == v ? u : idx[t * 3 + k]];
            const Box box = TriBox(p[0], p[1], p[2]);
            ++visit;
            grid.ForCells(box, [&](uint64_t key) {
                if (!ok) return;
                auto it = grid.cells.find(key);
                if (it == grid.cells.end()) return;
                for (int32_t o : it->second)
                {
                    if (o == t || seen[o] == visit || !triAlive[o]) continue;
                    seen[o] = visit;
                    if (!BoxesTouch(box, triBox[o])) continue;
                    Vec3 q[3];
                    bool removed = false;
                    for (int k = 0; k < 3; ++k)
                    {
                        int32_t w = idx[o * 3 + k];
                        if (w == v)
                        {
                            // The other triangle moves too (or goes, when it holds the edge).
                            const int32_t* oi = &idx[o * 3];
                            if (oi[0] == u || oi[1] == u || oi[2] == u) removed = true;
                            w = u;
                        }
                        q[k] = pos[w];
                    }
                    if (removed) continue;
                    if (TrianglesIntersect(p[0], p[1], p[2], q[0], q[1], q[2]))
                    {
                        ok = false;
                        ++stats.rejectedCrossing;
                        return;
                    }
                }
            });
        }
        if (!ok) continue;

        // Collapse v onto u.
        for (int32_t t : vertTris[v])
        {
            int32_t* corner = &idx[t * 3];
            if (corner[0] == u || corner[1] == u || corner[2] == u)
            {
                triAlive[t] = 0;
                for (int k = 0; k < 3; ++k)
                {
                    std::vector<int32_t>& list = vertTris[corner[k]];
                    if (corner[k] != v) list.erase(std::remove(list.begin(), list.end(), t), list.end());
                }
                continue;
            }
            for (int k = 0; k < 3; ++k) if (corner[k] == v) corner[k] = u;
            vertTris[u].push_back(t);
            triBox[t] = TriBox(pos[corner[0]], pos[corner[1]], pos[corner[2]]);
            grid.Insert(t, triBox[t]);
        }
        vertTris[v].clear();
        quadric[u] = quadric[u] + quadric[v];
        ++stamp[u];
        ++stamp[v];
        ++stats.collapses;
        neighbours(u, ringTo);
        for (int32_t w : ringTo) push(u, w);
    }

    // Compact.
    std::vector<int32_t> remap(numVerts, -1);
    std::vector<Vec3> outPos;
    std::vector<int32_t> outIdx;
    for (size_t t = 0; t < numTris; ++t)
    {
        if (!triAlive[t]) continue;
        for (int k = 0; k < 3; ++k)
        {
            int32_t& r = remap[idx[t * 3 + k]];
            if (r < 0)
            {
                r = static_cast<int32_t>(outPos.size());
                outPos.push_back(pos[idx[t * 3 + k]]);
            }
            outIdx.push_back(r);
        }
    }
    mesh.positions = std::move(outPos);
    mesh.indices = std::move(outIdx);
    return stats;
}
} // namespace ewspatial
