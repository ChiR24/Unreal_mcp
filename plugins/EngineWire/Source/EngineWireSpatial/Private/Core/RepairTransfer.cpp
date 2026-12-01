// Copyright (c) 2025 EngineWire Contributors
//
// Attributes onto a rebuilt surface (RepairRemesh.cpp): from the nearest original surface of the same chart.

#include "RepairInternal.h"

#include <cmath>
#include <functional>
#include <unordered_map>

namespace ewspatial
{
namespace repair
{
namespace
{
/**
 * Charts of the source: triangles joined across an edge whose two corners carry the same attributes on both sides
 * (normals aside: a hard edge does not cut a UV chart). A UV seam, a colour break or a material edge separates charts.
 */
std::vector<int> SourceCharts(const AttributedMesh& source)
{
    const size_t numTris = source.NumTris();
    const int n = source.numCornerProps;
    std::vector<int> parent(numTris);
    for (size_t i = 0; i < numTris; ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    auto sameCorner = [&](size_t t1, int32_t vertex, size_t t2) {
        int c1 = 0, c2 = 0;
        while (c1 < 3 && source.indices[t1 * 3 + c1] != vertex) ++c1;
        while (c2 < 3 && source.indices[t2 * 3 + c2] != vertex) ++c2;
        if (c1 == 3 || c2 == 3) return false;
        const double* a = &source.cornerProps[(t1 * 3 + c1) * n];
        const double* b = &source.cornerProps[(t2 * 3 + c2) * n];
        for (int k = 0; k < n; ++k)
        {
            if (source.normalProp >= 0 && k >= source.normalProp && k < source.normalProp + 3) continue;
            if (std::fabs(a[k] - b[k]) > 1e-6) return false;
        }
        return true;
    };
    std::unordered_map<uint64_t, size_t> firstUse;
    for (size_t t = 0; t < numTris; ++t)
    {
        for (int c = 0; c < 3; ++c)
        {
            const int32_t va = source.indices[t * 3 + c], vb = source.indices[t * 3 + (c + 1) % 3];
            const uint64_t key = UEdge(va, vb);
            auto it = firstUse.find(key);
            if (it == firstUse.end())
            {
                firstUse.emplace(key, t);
                continue;
            }
            const size_t other = it->second;
            if (source.Group(t) != source.Group(other)) continue;
            if (n > 0 && !(sameCorner(t, va, other) && sameCorner(t, vb, other))) continue;
            parent[find(static_cast<int>(t))] = find(static_cast<int>(other));
        }
    }
    std::vector<int> chart(numTris);
    for (size_t t = 0; t < numTris; ++t) chart[t] = find(static_cast<int>(t));
    return chart;
}

/** Barycentrics of p projected onto triangle (a, b, c)'s plane, outside it as well (extrapolated). */
void PlaneBarycentrics(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, double& u, double& v, double& w)
{
    const Vec3 e0 = b - a, e1 = c - a, d = p - a;
    const double d00 = Dot(e0, e0), d01 = Dot(e0, e1), d11 = Dot(e1, e1), d20 = Dot(d, e0), d21 = Dot(d, e1);
    const double den = d00 * d11 - d01 * d01;
    if (!(std::fabs(den) > 0.0))
    {
        u = 1.0; v = w = 0.0;
        return;
    }
    v = (d11 * d20 - d01 * d21) / den;
    w = (d00 * d21 - d01 * d20) / den;
    u = 1.0 - v - w;
}

} // namespace

/**
 * Moves every corner attribute (normals, colours, each UV channel) and the groups over from the original. A new
 * triangle takes its group and chart from the original triangle nearest its centroid; each corner then interpolates
 * the nearest original triangle of that same chart, or, where the nearest lies across a seam, extends the anchor
 * triangle's attributes to it. A new triangle so never straddles a UV seam, and corners shared inside a chart agree.
 */
void TransferAttributes(const AttributedMesh& source, const FastWindingNumber& sourceTree, AttributedMesh& target,
                        const ParallelForFn& parallelFor)
{
    const int n = source.numCornerProps;
    target.numCornerProps = n;
    target.normalProp = source.normalProp;
    const size_t numTris = target.NumTris();
    target.cornerProps.assign(numTris * 3 * static_cast<size_t>(n), 0.0);
    target.triGroup.assign(numTris, 0);
    const std::vector<int> chart = SourceCharts(source);
    const bool hasNormal = source.normalProp >= 0 && source.normalProp + 3 <= n;
    parallelFor(numTris, [&](size_t t) {
        const Vec3 a = target.positions[target.indices[t * 3]], b = target.positions[target.indices[t * 3 + 1]],
                   c = target.positions[target.indices[t * 3 + 2]];
        int anchor;
        double u, v, w;
        sourceTree.NearestDistance((a + b + c) / 3.0, anchor, u, v, w);
        if (anchor < 0) return;
        target.triGroup[t] = source.Group(static_cast<size_t>(anchor));
        if (n == 0) return;
        Vec3 face = Cross(b - a, c - a);
        const double faceLen = Length(face);
        if (faceLen > 0.0) face = face / faceLen;
        for (int corner = 0; corner < 3; ++corner)
        {
            const Vec3 p = target.positions[target.indices[t * 3 + corner]];
            int tri;
            sourceTree.NearestDistance(p, tri, u, v, w);
            if (tri < 0 || chart[static_cast<size_t>(tri)] != chart[static_cast<size_t>(anchor)])
            {
                tri = anchor;
                const size_t s3 = static_cast<size_t>(anchor) * 3;
                PlaneBarycentrics(p, source.positions[source.indices[s3]], source.positions[source.indices[s3 + 1]],
                                  source.positions[source.indices[s3 + 2]], u, v, w);
            }
            double* dst = &target.cornerProps[(t * 3 + corner) * n];
            const double* s0 = &source.cornerProps[(static_cast<size_t>(tri) * 3) * n];
            for (int k = 0; k < n; ++k) dst[k] = s0[k] * u + s0[n + k] * v + s0[2 * n + k] * w;
            if (hasNormal)
            {
                // The original's shading, hard edges included; the face's own normal where the new surface turns
                // away from it (the middle of a cap, a membrane), so nothing shades inside out.
                double* nrm = dst + source.normalProp;
                Vec3 nv{nrm[0], nrm[1], nrm[2]};
                const double len = Length(nv);
                nv = len > 0.0 ? nv / len : face;
                if (Dot(nv, face) < 0.5) nv = face;
                nrm[0] = nv.x;
                nrm[1] = nv.y;
                nrm[2] = nv.z;
            }
        }
    });
}
} // namespace repair
} // namespace ewspatial
