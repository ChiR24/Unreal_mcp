// Copyright (c) 2025 EngineWire Contributors

#include "ExactPredicates.h"

#include <cmath>
#include <algorithm>

// The expansions rely on IEEE rounding of each operation as written.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#endif

namespace ewspatial
{
namespace
{
// Expansions are arrays of nonoverlapping doubles, smallest first, zeros dropped; each function returns the length.

// Knuth's two-sum and an FMA two-product: x + y is exactly a + b (a * b), with y the rounding error of x.
inline void TwoSum(double a, double b, double& x, double& y)
{
    x = a + b;
    const double bv = x - a;
    const double av = x - bv;
    y = (a - av) + (b - bv);
}
inline void TwoProduct(double a, double b, double& x, double& y)
{
    x = a * b;
    y = std::fma(a, b, -x);
}

/** a - b exactly. */
int Diff(double a, double b, double* h)
{
    double x, y;
    TwoSum(a, -b, x, y);
    int n = 0;
    if (y != 0.0) h[n++] = y;
    if (x != 0.0) h[n++] = x;
    return n;
}

/** Shewchuk's FAST-EXPANSION-SUM with zero elimination, with Two-Sum throughout: h = e + f. */
int Sum(int elen, const double* e, int flen, const double* f, double* h)
{
    if (elen == 0)
    {
        std::copy(f, f + flen, h);
        return flen;
    }
    if (flen == 0)
    {
        std::copy(e, e + elen, h);
        return elen;
    }
    int ei = 0, fi = 0, hn = 0;
    double q;
    if ((f[0] > e[0]) == (f[0] > -e[0])) q = e[ei++];
    else q = f[fi++];
    while (ei < elen || fi < flen)
    {
        double next;
        if (fi >= flen || (ei < elen && (f[fi] > e[ei]) == (f[fi] > -e[ei]))) next = e[ei++];
        else next = f[fi++];
        double sum, err;
        TwoSum(q, next, sum, err);
        if (err != 0.0) h[hn++] = err;
        q = sum;
    }
    if (q != 0.0 || hn == 0) h[hn++] = q;
    return hn;
}

/** Shewchuk's SCALE-EXPANSION with zero elimination: h = e * b. */
int Scale(int elen, const double* e, double b, double* h)
{
    if (elen == 0 || b == 0.0) return 0;
    int hn = 0;
    double q, err;
    TwoProduct(e[0], b, q, err);
    if (err != 0.0) h[hn++] = err;
    for (int i = 1; i < elen; ++i)
    {
        double p1, p0, sum;
        TwoProduct(e[i], b, p1, p0);
        TwoSum(q, p0, sum, err);
        if (err != 0.0) h[hn++] = err;
        TwoSum(p1, sum, q, err);
        if (err != 0.0) h[hn++] = err;
    }
    if (q != 0.0) h[hn++] = q;
    return hn;
}

/** h = e * f, for elen <= 32 and 2 * elen * flen <= 192. */
int Multiply(int elen, const double* e, int flen, const double* f, double* h)
{
    double part[64], acc[2][192];
    int n = 0, which = 0;
    for (int i = 0; i < flen; ++i)
    {
        const int pn = Scale(elen, e, f[i], part);
        n = Sum(n, acc[which], pn, part, acc[1 - which]);
        which = 1 - which;
    }
    std::copy(acc[which], acc[which] + n, h);
    return n;
}

int Negate(int n, double* e)
{
    for (int i = 0; i < n; ++i) e[i] = -e[i];
    return n;
}

/** The sign of an expansion is the sign of its largest (last) term. */
int Sign(int n, const double* e)
{
    for (int i = n; i-- > 0;)
        if (e[i] != 0.0) return e[i] > 0.0 ? 1 : -1;
    return 0;
}

/** a * d - b * c for two-term expansions. */
int Cross2(int an, const double* a, int bn, const double* b, int cn, const double* c, int dn, const double* d, double* h)
{
    double l[8], r[8];
    const int ln = Multiply(an, a, dn, d, l);
    const int rn = Negate(Multiply(bn, b, cn, c, r), r);
    return Sum(ln, l, rn, r, h);
}

constexpr double kEpsilon = 1.1102230246251565e-16; // 2^-53
// Shewchuk's first-stage error bounds, applied to the permanent of the rounded differences.
constexpr double kOrient3DBound = (7.0 + 56.0 * kEpsilon) * kEpsilon;
constexpr double kOrient2DBound = (3.0 + 16.0 * kEpsilon) * kEpsilon;
} // namespace

int Orient3D(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d)
{
    // det [b - a; c - a; d - a], filtered.
    const double bx = b.x - a.x, by = b.y - a.y, bz = b.z - a.z;
    const double cx = c.x - a.x, cy = c.y - a.y, cz = c.z - a.z;
    const double dx = d.x - a.x, dy = d.y - a.y, dz = d.z - a.z;
    const double m1 = cy * dz - cz * dy, m2 = cz * dx - cx * dz, m3 = cx * dy - cy * dx;
    const double det = bx * m1 + by * m2 + bz * m3;
    const double permanent = std::fabs(bx) * (std::fabs(cy * dz) + std::fabs(cz * dy)) +
                             std::fabs(by) * (std::fabs(cz * dx) + std::fabs(cx * dz)) +
                             std::fabs(bz) * (std::fabs(cx * dy) + std::fabs(cy * dx));
    const double bound = kOrient3DBound * permanent;
    if (det > bound) return 1;
    if (det < -bound) return -1;
    // A repeated point (the common case between neighbouring triangles) makes two rows equal or one zero.
    auto same = [](const Vec3& p, const Vec3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
    if (same(a, b) || same(a, c) || same(a, d) || same(b, c) || same(b, d) || same(c, d)) return 0;

    double e[3][2], f[3][2], g[3][2];
    int en[3], fn[3], gn[3];
    for (int k = 0; k < 3; ++k)
    {
        en[k] = Diff(b[k], a[k], e[k]);
        fn[k] = Diff(c[k], a[k], f[k]);
        gn[k] = Diff(d[k], a[k], g[k]);
    }
    // det = e . (f x g)
    double n[3][16], t[3][64], s01[128], total[192];
    int nn[3], tn[3];
    nn[0] = Cross2(fn[1], f[1], fn[2], f[2], gn[1], g[1], gn[2], g[2], n[0]);
    nn[1] = Cross2(fn[2], f[2], fn[0], f[0], gn[2], g[2], gn[0], g[0], n[1]);
    nn[2] = Cross2(fn[0], f[0], fn[1], f[1], gn[0], g[0], gn[1], g[1], n[2]);
    for (int k = 0; k < 3; ++k) tn[k] = Multiply(en[k], e[k], nn[k], n[k], t[k]);
    const int sn = Sum(tn[0], t[0], tn[1], t[1], s01);
    return Sign(Sum(sn, s01, tn[2], t[2], total), total);
}

int Orient2D(double ax, double ay, double bx, double by, double cx, double cy)
{
    const double l = (bx - ax) * (cy - ay), r = (by - ay) * (cx - ax);
    const double det = l - r;
    const double bound = kOrient2DBound * (std::fabs(l) + std::fabs(r));
    if (det > bound) return 1;
    if (det < -bound) return -1;
    double e1[2], e2[2], e3[2], e4[2], h[16];
    const int n1 = Diff(bx, ax, e1), n2 = Diff(cy, ay, e2), n3 = Diff(by, ay, e3), n4 = Diff(cx, ax, e4);
    // (bx - ax)(cy - ay) - (by - ay)(cx - ax)
    return Sign(Cross2(n1, e1, n3, e3, n4, e4, n2, e2, h), h);
}
} // namespace ewspatial

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
