// Copyright (c) 2025 EngineWire Contributors

#include "FastWindingNumber.h"

#include <algorithm>
#include <cmath>

namespace ewspatial
{
Vec3 ClosestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, double& u, double& v, double& w)
{
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) { u = 1; v = 0; w = 0; return a; }
    const Vec3 bp = p - b;
    const double d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) { u = 0; v = 1; w = 0; return b; }
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
    {
        const double t = d1 / (d1 - d3);
        u = 1 - t; v = t; w = 0;
        return a + ab * t;
    }
    const Vec3 cp = p - c;
    const double d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) { u = 0; v = 0; w = 1; return c; }
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
    {
        const double t = d2 / (d2 - d6);
        u = 1 - t; v = 0; w = t;
        return a + ac * t;
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0)
    {
        const double t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        u = 0; v = 1 - t; w = t;
        return b + (c - b) * t;
    }
    const double denom = va + vb + vc;
    if (!(std::fabs(denom) > 0.0))
    {
        u = 1; v = 0; w = 0; // degenerate triangle: its first corner
        return a;
    }
    const double inv = 1.0 / denom;
    v = vb * inv;
    w = vc * inv;
    u = 1.0 - v - w;
    return a + ab * v + ac * w;
}

double TriangleWinding(const Vec3& p, const Vec3& A, const Vec3& B, const Vec3& C)
{
    const Vec3 a = A - p, b = B - p, c = C - p;
    const double la = Length(a), lb = Length(b), lc = Length(c);
    if (la == 0.0 || lb == 0.0 || lc == 0.0) return 0.0; // on a corner: the contribution is undefined; take none
    const double det = Dot(a, Cross(b, c));
    const double div = la * lb * lc + Dot(a, b) * lc + Dot(b, c) * la + Dot(c, a) * lb;
    return std::atan2(det, div) * 2.0 * fwn::InvFourPi;
}

FastWindingNumber::FastWindingNumber(const Mesh& mesh, const Options& inOptions)
{
    Build(mesh, inOptions);
}

void FastWindingNumber::Build(const Mesh& mesh, const Options& inOptions)
{
    options = inOptions;
    options.leafSize = std::max(1, options.leafSize);
    options.order = std::min(2, std::max(0, options.order));
    tris.clear();
    order.clear();
    nodes.clear();
    bounds = Box();
    const size_t n = mesh.NumTris();
    tris.reserve(n);
    for (size_t t = 0; t < n; ++t)
    {
        if (t % 65536 == 0) CheckStop(options.stop);
        const int32_t i0 = mesh.indices[t * 3], i1 = mesh.indices[t * 3 + 1], i2 = mesh.indices[t * 3 + 2];
        if (i0 < 0 || i1 < 0 || i2 < 0) continue;
        const size_t np = mesh.positions.size();
        if (static_cast<size_t>(i0) >= np || static_cast<size_t>(i1) >= np || static_cast<size_t>(i2) >= np) continue;
        Tri tri;
        tri.a = mesh.positions[i0];
        tri.b = mesh.positions[i1];
        tri.c = mesh.positions[i2];
        tri.centroid = (tri.a + tri.b + tri.c) / 3.0;
        tri.areaNormal = Cross(tri.b - tri.a, tri.c - tri.a) * 0.5;
        tri.source = static_cast<int>(t);
        bounds.Add(tri.a);
        bounds.Add(tri.b);
        bounds.Add(tri.c);
        tris.push_back(tri);
    }
    order.resize(tris.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    if (tris.empty()) return;
    nodes.reserve(2 * tris.size() / static_cast<size_t>(options.leafSize) + 2);
    BuildNode(0, static_cast<int>(tris.size()), 0);
    options.stop = nullptr; // the flag is the caller's, for this build only
}

int FastWindingNumber::BuildNode(int first, int count, int depth)
{
    CheckStop(options.stop);
    const int index = static_cast<int>(nodes.size());
    nodes.emplace_back();
    {
        Node& node = nodes[index];
        node.first = first;
        node.count = count;
        for (int i = first; i < first + count; ++i)
        {
            const Tri& t = tris[order[i]];
            node.box.Add(t.a);
            node.box.Add(t.b);
            node.box.Add(t.c);
        }
        Fit(node);
    }
    if (count <= options.leafSize || depth > 60) return index;

    // Split the centroids at the median of their longest axis.
    Box centroids;
    for (int i = first; i < first + count; ++i) centroids.Add(tris[order[i]].centroid);
    const Vec3 size = centroids.Size();
    const int axis = (size.x >= size.y && size.x >= size.z) ? 0 : (size.y >= size.z ? 1 : 2);
    if (!(size[axis] > 0.0)) return index; // every centroid in one place: nothing to split by
    const int mid = first + count / 2;
    std::nth_element(order.begin() + first, order.begin() + mid, order.begin() + first + count,
                     [&](int l, int r) { return tris[l].centroid[axis] < tris[r].centroid[axis]; });
    const int left = BuildNode(first, mid - first, depth + 1);
    const int right = BuildNode(mid, first + count - mid, depth + 1);
    nodes[index].left = left;
    nodes[index].right = right;
    return index;
}

void FastWindingNumber::Fit(Node& node) const
{
    // Area-weighted centre.
    double area = 0.0;
    Vec3 weighted;
    for (int i = node.first; i < node.first + node.count; ++i)
    {
        const Tri& t = tris[order[i]];
        const double a = Length(t.areaNormal);
        area += a;
        weighted += t.centroid * a;
    }
    node.center = area > 0.0 ? weighted / area : node.box.Center();
    const Vec3& p = node.center;
    node.t0 = Vec3();
    node.t1.fill(0.0);
    node.t2.fill(0.0);
    double radiusSq = 0.0;
    for (int i = node.first; i < node.first + node.count; ++i)
    {
        const Tri& t = tris[order[i]];
        const Vec3& an = t.areaNormal;
        node.t0 += an;
        const Vec3 dc = t.centroid - p;
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) node.t1[j * 3 + k] += dc[j] * an[k];
        // Exact second moment of the triangle about p: A/12 (sum e e^T + s s^T), e the corners less p, s their sum.
        const Vec3 e0 = t.a - p, e1 = t.b - p, e2 = t.c - p;
        const Vec3 s = e0 + e1 + e2;
        for (int pr = 0; pr < 6; ++pr)
        {
            const int j = fwn::PairJ[pr], k = fwn::PairK[pr];
            const double m = (e0[j] * e0[k] + e1[j] * e1[k] + e2[j] * e2[k] + s[j] * s[k]) / 12.0;
            for (int c = 0; c < 3; ++c) node.t2[pr * 3 + c] += m * an[c];
        }
        radiusSq = std::max(radiusSq, std::max(LengthSq(e0), std::max(LengthSq(e1), LengthSq(e2))));
    }
    node.radius = std::sqrt(radiusSq);
}

} // namespace ewspatial
