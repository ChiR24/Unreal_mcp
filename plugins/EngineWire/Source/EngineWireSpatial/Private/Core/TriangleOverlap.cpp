// Copyright (c) 2025 EngineWire Contributors

// Triangle pair crossing by Guigue and Devillers (2003), "Fast and robust triangle-triangle overlap test using
// orientation predicates": every decision is the sign of an orientation determinant, and those signs are exact
// (ExactPredicates.cpp), so the answer has no tolerance and no false hits between near-touching slivers. The test is
// made strict: two triangles cross when the parts of the intersection line inside each overlap in more than a point and
// some of that overlap is inside one of them, so triangles that only touch along their edges or corners do not count.

#include "ExactPredicates.h"
#include "MeshTopology.h"

#include <cmath>

namespace ewspatial
{
namespace
{
/** Do the intervals that triangles p1q1r1 and p2q2r2 cut on their common line overlap strictly (p1 and p2 alone). */
bool CheckMinMax(const Vec3& p1, const Vec3& q1, const Vec3& r1, const Vec3& p2, const Vec3& q2, const Vec3& r2)
{
    if (Orient3D(q1, p2, p1, q2) >= 0) return false;
    return Orient3D(p1, p2, r1, r2) < 0;
}

/** Strict overlap of two coplanar triangles, projected onto the axis plane where the normal is largest. */
bool CoplanarCross(const Vec3 a[3], const Vec3 b[3])
{
    const Vec3 n = Cross(a[1] - a[0], a[2] - a[0]);
    const double nx = std::fabs(n.x), ny = std::fabs(n.y), nz = std::fabs(n.z);
    const int drop = (nx >= ny && nx >= nz) ? 0 : (ny >= nz ? 1 : 2);
    const int u = drop == 0 ? 1 : 0, v = drop == 2 ? 1 : 2;
    auto o = [u, v](const Vec3& p, const Vec3& q, const Vec3& r) { return Orient2D(p[u], p[v], q[u], q[v], r[u], r[v]); };
    const int sa = o(a[0], a[1], a[2]), sb = o(b[0], b[1], b[2]);
    if (sa == 0 || sb == 0) return false; // a degenerate triangle encloses nothing
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            const Vec3 &p = a[i], &q = a[(i + 1) % 3], &r = b[j], &s = b[(j + 1) % 3];
            const int o1 = o(p, q, r), o2 = o(p, q, s), o3 = o(r, s, p), o4 = o(r, s, q);
            if (o1 * o2 < 0 && o3 * o4 < 0) return true;
        }
    auto inside = [&o](const Vec3& p, const Vec3 t[3], int sign) {
        return o(t[0], t[1], p) == sign && o(t[1], t[2], p) == sign && o(t[2], t[0], p) == sign;
    };
    for (int i = 0; i < 3; ++i)
        if (inside(a[i], b, sb) || inside(b[i], a, sa)) return true;
    // Every corner on the other's boundary and no edge crossing: the two cover each other, or touch only along edges.
    // Their centroids decide (a rounded point, far from any edge in this case).
    const Vec3 ca = (a[0] + a[1] + a[2]) / 3.0, cb = (b[0] + b[1] + b[2]) / 3.0;
    return inside(ca, b, sb) || inside(cb, a, sa);
}

/** p1 is alone on its side of the other plane; dp2, dq2, dr2 are the other triangle's signs against this plane. */
bool TriTri3D(const Vec3& p1, const Vec3& q1, const Vec3& r1, const Vec3& p2, const Vec3& q2, const Vec3& r2, int dp2,
              int dq2, int dr2)
{
    if (dp2 > 0)
    {
        if (dq2 > 0) return CheckMinMax(p1, r1, q1, r2, p2, q2);
        if (dr2 > 0) return CheckMinMax(p1, r1, q1, q2, r2, p2);
        return CheckMinMax(p1, q1, r1, p2, q2, r2);
    }
    if (dp2 < 0)
    {
        if (dq2 < 0) return CheckMinMax(p1, q1, r1, r2, p2, q2);
        if (dr2 < 0) return CheckMinMax(p1, q1, r1, q2, r2, p2);
        return CheckMinMax(p1, r1, q1, p2, q2, r2);
    }
    if (dq2 < 0)
    {
        if (dr2 >= 0) return CheckMinMax(p1, r1, q1, q2, r2, p2);
        return CheckMinMax(p1, q1, r1, p2, q2, r2);
    }
    if (dq2 > 0)
    {
        if (dr2 > 0) return CheckMinMax(p1, r1, q1, p2, q2, r2);
        return CheckMinMax(p1, q1, r1, q2, r2, p2);
    }
    if (dr2 > 0) return CheckMinMax(p1, q1, r1, r2, p2, q2);
    if (dr2 < 0) return CheckMinMax(p1, r1, q1, r2, p2, q2);
    return false; // coplanar: handled by the caller
}
} // namespace

bool TrianglesIntersect(const Vec3& p1, const Vec3& q1, const Vec3& r1, const Vec3& p2, const Vec3& q2, const Vec3& r2)
{
    const int dp1 = Orient3D(r2, p2, q2, p1), dq1 = Orient3D(r2, p2, q2, q1), dr1 = Orient3D(r2, p2, q2, r1);
    if (dp1 * dq1 > 0 && dp1 * dr1 > 0) return false;
    const int dp2 = Orient3D(p1, q1, r1, p2), dq2 = Orient3D(p1, q1, r1, q2), dr2 = Orient3D(p1, q1, r1, r2);
    if (dp2 * dq2 > 0 && dp2 * dr2 > 0) return false;
    if (dp1 == 0 && dq1 == 0 && dr1 == 0)
    {
        const Vec3 a[3] = {p1, q1, r1}, b[3] = {p2, q2, r2};
        return CoplanarCross(a, b);
    }
    // Neither triangle passes through the other's plane, only meets it along an edge or at a corner: whatever they
    // share lies on both boundaries, so they touch rather than cross.
    auto cuts = [](int a, int b, int c) { return (a > 0 || b > 0 || c > 0) && (a < 0 || b < 0 || c < 0); };
    if (!cuts(dp1, dq1, dr1) && !cuts(dp2, dq2, dr2)) return false;
    // Rotate the first triangle so p1 is alone on its side, and swap the second's q2 and r2 when p1 is on the
    // negative side; the second's signs follow its own order.
    if (dp1 > 0)
    {
        if (dq1 > 0) return TriTri3D(r1, p1, q1, p2, r2, q2, dp2, dr2, dq2);
        if (dr1 > 0) return TriTri3D(q1, r1, p1, p2, r2, q2, dp2, dr2, dq2);
        return TriTri3D(p1, q1, r1, p2, q2, r2, dp2, dq2, dr2);
    }
    if (dp1 < 0)
    {
        if (dq1 < 0) return TriTri3D(r1, p1, q1, p2, q2, r2, dp2, dq2, dr2);
        if (dr1 < 0) return TriTri3D(q1, r1, p1, p2, q2, r2, dp2, dq2, dr2);
        return TriTri3D(p1, q1, r1, p2, r2, q2, dp2, dr2, dq2);
    }
    if (dq1 < 0)
    {
        if (dr1 >= 0) return TriTri3D(q1, r1, p1, p2, r2, q2, dp2, dr2, dq2);
        return TriTri3D(p1, q1, r1, p2, q2, r2, dp2, dq2, dr2);
    }
    if (dq1 > 0)
    {
        if (dr1 > 0) return TriTri3D(p1, q1, r1, p2, r2, q2, dp2, dr2, dq2);
        return TriTri3D(q1, r1, p1, p2, q2, r2, dp2, dq2, dr2);
    }
    if (dr1 > 0) return TriTri3D(r1, p1, q1, p2, q2, r2, dp2, dq2, dr2);
    return TriTri3D(r1, p1, q1, p2, r2, q2, dp2, dr2, dq2);
}
} // namespace ewspatial
