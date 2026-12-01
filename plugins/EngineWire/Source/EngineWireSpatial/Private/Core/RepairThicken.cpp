// Copyright (c) 2025 EngineWire Contributors
//
// Exact thickening of an open sheet: the sheet is offset half the thickness to each side along its area-weighted vertex
// normals, the back copy turned to face away, and every boundary edge closed by a side quad. Flat stays flat, every
// feature of the sheet is kept, and the result is twice the sheet plus its rim, where the level-set solidify rounds
// what is finer than its grid cell and returns a dense mesh. The slab is accepted only when it is a closed, oriented,
// edge- and vertex-manifold solid that does not pass through itself (the exact test) and that Manifold takes; a sheet
// that folds too tightly for its thickness fails that check and goes to the level set instead.

#include "MeshTopology.h"
#include "RepairInternal.h"

#include <unordered_map>

namespace ewspatial
{
namespace repair
{
namespace
{
void PushCorner(AttributedMesh& m, const std::vector<double>& pool, int64_t row, int numProps, int normalProp, const Vec3* normal)
{
    const size_t base = m.cornerProps.size();
    for (int k = 0; k < numProps; ++k) m.cornerProps.push_back(pool[static_cast<size_t>(row) * numProps + k]);
    if (normal && normalProp >= 0 && normalProp + 3 <= numProps)
    {
        m.cornerProps[base + normalProp] = normal->x;
        m.cornerProps[base + normalProp + 1] = normal->y;
        m.cornerProps[base + normalProp + 2] = normal->z;
    }
}
} // namespace

bool HasRim(const std::vector<WorkTri>& tris)
{
    std::unordered_map<uint64_t, int> count;
    for (const WorkTri& t : tris)
        for (int c = 0; c < 3; ++c) ++count[UEdge(t.v[c], t.v[(c + 1) % 3])];
    for (const auto& kv : count)
        if (kv.second == 1) return true;
    return false;
}

bool ThickenSheet(const std::vector<Vec3>& positions, const std::vector<WorkTri>& tris, const std::vector<double>& pool, int numProps,
                  int normalProp, double thickness, const RepairOptions& options, ShellOutcome& outcome)
{
    outcome = ShellOutcome();
    // Each edge walked once each way inside, once on the rim; anything else is not a sheet that offsets cleanly.
    std::unordered_map<uint64_t, int> directed; // (a << 32 | b) -> owning triangle
    for (size_t t = 0; t < tris.size(); ++t)
    {
        for (int c = 0; c < 3; ++c)
        {
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(tris[t].v[c])) << 32) | static_cast<uint32_t>(tris[t].v[(c + 1) % 3]);
            if (!directed.emplace(key, static_cast<int>(t)).second)
            {
                outcome.reason = "the sheet is not consistently oriented";
                return false;
            }
        }
    }
    if (!HasRim(tris))
    {
        outcome.reason = "the shell has no rim to thicken from";
        return false;
    }
    std::unordered_map<int32_t, int32_t> local; // shell vertex -> top index; bottom is top + count
    std::vector<int32_t> order;
    std::vector<Vec3> normal;
    for (const WorkTri& t : tris)
    {
        const Vec3 n = Cross(positions[t.v[1]] - positions[t.v[0]], positions[t.v[2]] - positions[t.v[0]]);
        for (int c = 0; c < 3; ++c)
        {
            auto it = local.emplace(t.v[c], static_cast<int32_t>(order.size())).first;
            if (it->second == static_cast<int32_t>(order.size()))
            {
                order.push_back(t.v[c]);
                normal.push_back(Vec3());
            }
            normal[it->second] = normal[it->second] + n;
        }
    }
    const int32_t count = static_cast<int32_t>(order.size());
    AttributedMesh m;
    m.numCornerProps = numProps;
    m.normalProp = normalProp;
    m.positions.resize(static_cast<size_t>(count) * 2);
    for (int32_t i = 0; i < count; ++i)
    {
        const double len = Length(normal[i]);
        if (!(len > 0.0))
        {
            outcome.reason = "a sheet vertex has no normal";
            return false;
        }
        normal[i] = normal[i] * (1.0 / len);
        m.positions[i] = positions[order[i]] + normal[i] * (0.5 * thickness);
        m.positions[count + i] = positions[order[i]] - normal[i] * (0.5 * thickness);
    }
    auto addTri = [&](int32_t a, int32_t b, int32_t c, int32_t group, bool closure) {
        m.indices.push_back(a);
        m.indices.push_back(b);
        m.indices.push_back(c);
        m.triGroup.push_back(group);
        m.triClosure.push_back(closure ? 1 : 0);
    };
    // Front and back.
    for (const WorkTri& t : tris)
    {
        const int32_t a = local[t.v[0]], b = local[t.v[1]], c = local[t.v[2]];
        addTri(a, b, c, t.group, t.closure);
        for (int k = 0; k < 3; ++k) PushCorner(m, pool, t.cp[k], numProps, normalProp, nullptr);
    }
    for (const WorkTri& t : tris)
    {
        const int32_t a = local[t.v[0]], b = local[t.v[1]], c = local[t.v[2]];
        addTri(count + a, count + c, count + b, t.group, t.closure);
        for (const int k : {0, 2, 1})
        {
            const Vec3 back = normal[local[t.v[k]]] * -1.0;
            PushCorner(m, pool, t.cp[k], numProps, normalProp, &back);
        }
    }
    // The rim: for a boundary edge a -> b of the front, the side is (b+, a+, a-) and (b+, a-, b-).
    for (const WorkTri& t : tris)
    {
        for (int c = 0; c < 3; ++c)
        {
            const int32_t va = t.v[c], vb = t.v[(c + 1) % 3];
            const uint64_t reverse = (static_cast<uint64_t>(static_cast<uint32_t>(vb)) << 32) | static_cast<uint32_t>(va);
            if (directed.count(reverse)) continue;
            const int32_t a = local[va], b = local[vb];
            const Vec3 side = Cross(m.positions[a] - m.positions[b], m.positions[count + a] - m.positions[b]);
            const double sl = Length(side);
            const Vec3 sn = sl > 0.0 ? side * (1.0 / sl) : Vec3();
            const int64_t ra = t.cp[c], rb = t.cp[(c + 1) % 3];
            addTri(b, a, count + a, t.group, true);
            PushCorner(m, pool, rb, numProps, normalProp, &sn);
            PushCorner(m, pool, ra, numProps, normalProp, &sn);
            PushCorner(m, pool, ra, numProps, normalProp, &sn);
            addTri(b, count + a, count + b, t.group, true);
            PushCorner(m, pool, rb, numProps, normalProp, &sn);
            PushCorner(m, pool, ra, numProps, normalProp, &sn);
            PushCorner(m, pool, rb, numProps, normalProp, &sn);
        }
    }
    const TopologyReport check = AnalyzeTopology(m.AsMesh(), -1.0, true, options.parallelFor);
    if (!check.Manifold() || check.selfIntersections > 0 || !(check.volume > 0.0))
    {
        outcome.reason = check.selfIntersections > 0 ? "the sheet folds too tightly for its thickness" : "the slab is not a closed manifold";
        return false;
    }
    const ManifoldResult valid = ValidateManifold(m);
    if (!valid.ok)
    {
        outcome.reason = "Manifold refused the slab: " + valid.error;
        return false;
    }
    outcome.ok = true;
    outcome.tier = "solidify";
    outcome.mesh = std::move(m);
    return true;
}
} // namespace repair
} // namespace ewspatial
