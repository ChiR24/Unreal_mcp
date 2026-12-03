// Copyright (c) 2025 EngineWire Contributors
//
// How far a repair moved the surface: the two-sided distance between the result and the original (RepairInternal.h).

#include "RepairInternal.h"

#include <cmath>

namespace ewspatial
{
namespace repair
{
Deviation MeasureDeviation(const Mesh& original, const AttributedMesh& resultMesh, const ParallelForFn& parallelFor)
{
    Deviation out;
    const Mesh result = resultMesh.AsMesh();
    if (original.indices.empty() || result.indices.empty()) return out;
    const FastWindingNumber toOriginal(original);
    const FastWindingNumber toResult(result);
    auto vertices = [](const Mesh& m) {
        std::vector<Vec3> pts;
        std::vector<bool> used(m.positions.size(), false);
        for (int32_t i : m.indices) used[static_cast<size_t>(i)] = true;
        for (size_t i = 0; i < used.size(); ++i)
            if (used[i]) pts.push_back(m.positions[i]);
        return pts;
    };
    auto centroids = [](const Mesh& m) {
        std::vector<Vec3> pts;
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
            pts.push_back((m.positions[m.indices[t]] + m.positions[m.indices[t + 1]] + m.positions[m.indices[t + 2]]) / 3.0);
        return pts;
    };
    // The result's vertices against the original; the original's vertices and centroids (a long triangle's middle can
    // be lost while its corners stay) against the result, less what the result buries (|winding| >= 0.75: inner
    // walls a union removes; surface the result only grazes reads near 0.5). The result's centroids go to closure:
    // the middle of a cap over a hole lies off the original by design, as far as the hole is wide.
    // A vertex only caps and slab rims use (the repair added it to close an opening) is closure, not deviation.
    std::vector<Vec3> fromResult, closingVerts, fromOriginal = vertices(original);
    {
        std::vector<char> use(result.positions.size(), 0); // bit 1: an original-surface triangle, bit 2: a closing one
        for (size_t t = 0; t < resultMesh.NumTris(); ++t)
            for (int c = 0; c < 3; ++c) use[static_cast<size_t>(result.indices[t * 3 + c])] |= resultMesh.Closure(t) ? 2 : 1;
        for (size_t i = 0; i < use.size(); ++i)
        {
            if (use[i] & 1) fromResult.push_back(result.positions[i]);
            else if (use[i] & 2) closingVerts.push_back(result.positions[i]);
        }
    }
    std::vector<Vec3> resultMiddles = centroids(result);
    const std::vector<Vec3> originalMiddles = centroids(original);
    resultMiddles.insert(resultMiddles.end(), closingVerts.begin(), closingVerts.end());
    fromOriginal.insert(fromOriginal.end(), originalMiddles.begin(), originalMiddles.end());
    std::vector<double> d1(fromResult.size()), d2(fromOriginal.size()), d3(resultMiddles.size());
    parallelFor(d1.size(), [&](size_t i) {
        int tri; double u, v, w;
        d1[i] = toOriginal.NearestDistance(fromResult[i], tri, u, v, w);
    });
    parallelFor(d2.size(), [&](size_t i) {
        int tri; double u, v, w;
        d2[i] = std::fabs(toResult.Query(fromOriginal[i])) >= 0.75 ? -1.0 : toResult.NearestDistance(fromOriginal[i], tri, u, v, w);
    });
    parallelFor(d3.size(), [&](size_t i) {
        int tri; double u, v, w;
        d3[i] = toOriginal.NearestDistance(resultMiddles[i], tri, u, v, w);
    });
    double sum = 0.0;
    size_t count = 0;
    for (double d : d1)
        if (d < 1e299) { sum += d; out.max = std::max(out.max, d); ++count; }
    for (double d : d2)
        if (d >= 0.0 && d < 1e299) { sum += d; out.max = std::max(out.max, d); ++count; }
    out.closure = out.max;
    for (double d : d3)
        if (d < 1e299) out.closure = std::max(out.closure, d);
    out.mean = count ? sum / static_cast<double>(count) : 0.0;
    return out;
}
} // namespace repair
} // namespace ewspatial
