// Copyright (c) 2025 EngineWire Contributors
//
// WeldPositions (MeshTopology.h): positions within a tolerance made one vertex, by a hash grid of cell size tolerance,
// or identical positions only at tolerance 0.

#include "MeshTopology.h"

#include <cmath>
#include <functional>
#include <unordered_map>

namespace ewspatial
{
std::vector<int32_t> WeldPositions(const std::vector<Vec3>& positions, double tolerance, std::vector<Vec3>& outPositions, StopFlag stop)
{
    std::vector<int32_t> remap(positions.size(), -1);
    outPositions.clear();
    if (!(tolerance > 0.0))
    {
        // Identical positions only.
        struct Hash { size_t operator()(const Vec3& v) const { return std::hash<double>()(v.x) ^ (std::hash<double>()(v.y) * 31) ^ (std::hash<double>()(v.z) * 131); } };
        struct Eq { bool operator()(const Vec3& a, const Vec3& b) const { return a.x == b.x && a.y == b.y && a.z == b.z; } };
        std::unordered_map<Vec3, int32_t, Hash, Eq> seen;
        for (size_t i = 0; i < positions.size(); ++i)
        {
            if (i % 4096 == 0) CheckStop(stop);
            auto it = seen.find(positions[i]);
            if (it != seen.end()) { remap[i] = it->second; continue; }
            const int32_t id = static_cast<int32_t>(outPositions.size());
            seen.emplace(positions[i], id);
            outPositions.push_back(positions[i]);
            remap[i] = id;
        }
        return remap;
    }
    // Hash grid of cell size tolerance: a vertex joins the first kept vertex within tolerance in its 27 cells.
    auto cellOf = [tolerance](double v) { return static_cast<int64_t>(std::floor(v / tolerance)); };
    auto key = [](int64_t x, int64_t y, int64_t z) {
        return (static_cast<uint64_t>(x) * 73856093ull) ^ (static_cast<uint64_t>(y) * 19349663ull) ^ (static_cast<uint64_t>(z) * 83492791ull);
    };
    std::unordered_multimap<uint64_t, int32_t> grid;
    grid.reserve(positions.size() * 2);
    const double tolSq = tolerance * tolerance;
    for (size_t i = 0; i < positions.size(); ++i)
    {
        if (i % 4096 == 0) CheckStop(stop);
        const Vec3& p = positions[i];
        const int64_t cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        int32_t found = -1;
        for (int64_t dx = -1; dx <= 1 && found < 0; ++dx)
            for (int64_t dy = -1; dy <= 1 && found < 0; ++dy)
                for (int64_t dz = -1; dz <= 1 && found < 0; ++dz)
                {
                    auto range = grid.equal_range(key(cx + dx, cy + dy, cz + dz));
                    for (auto it = range.first; it != range.second; ++it)
                        if (LengthSq(outPositions[it->second] - p) <= tolSq) { found = it->second; break; }
                }
        if (found < 0)
        {
            found = static_cast<int32_t>(outPositions.size());
            outPositions.push_back(p);
            grid.emplace(key(cx, cy, cz), found);
        }
        remap[i] = found;
    }
    return remap;
}
} // namespace ewspatial
