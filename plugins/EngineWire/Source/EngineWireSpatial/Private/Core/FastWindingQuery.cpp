// Copyright (c) 2025 EngineWire Contributors

// Fast winding number queries (Barill et al. 2018): a node far enough from the point is taken whole by its order-0..2
// Taylor expansion, a near leaf by the exact solid angles of its triangles; and the nearest-triangle search.

#include "FastWindingNumber.h"

#include <algorithm>
#include <cmath>

namespace ewspatial
{
double FastWindingNumber::EvalNode(const Node& node, const Vec3& q) const
{
    // w ~ f(r).t0 + d_j f_i(r) t1_ji + 1/2 d_jk f_i(r) t2_jki, f(y) = y / (4 pi |y|^3), r = p - q.
    const Vec3 r = node.center - q;
    const double r2 = LengthSq(r);
    const double R = std::sqrt(r2);
    const double inv1 = 1.0 / R;
    const double inv3 = inv1 / r2;
    double sum = Dot(r, node.t0) * inv3;
    if (options.order >= 1)
    {
        const double inv5 = inv3 / r2;
        double s1 = 0.0;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
            {
                const double d = (i == j ? inv3 : 0.0) - 3.0 * r[i] * r[j] * inv5;
                s1 += d * node.t1[j * 3 + i];
            }
        sum += s1;
        if (options.order >= 2)
        {
            const double inv7 = inv5 / r2;
            double s2 = 0.0;
            for (int pr = 0; pr < 6; ++pr)
            {
                const int j = fwn::PairJ[pr], k = fwn::PairK[pr];
                for (int i = 0; i < 3; ++i)
                {
                    const double kron = (i == j ? r[k] : 0.0) + (i == k ? r[j] : 0.0) + (j == k ? r[i] : 0.0);
                    const double d = -3.0 * kron * inv5 + 15.0 * r[i] * r[j] * r[k] * inv7;
                    s2 += fwn::PairWeight[pr] * d * node.t2[pr * 3 + i];
                }
            }
            sum += 0.5 * s2;
        }
    }
    return sum * fwn::InvFourPi;
}

double FastWindingNumber::QueryNode(int nodeIndex, const Vec3& q, Stats* stats) const
{
    // Iterative descent with a fixed stack: the tree is at most ~62 levels deep.
    int stack[128];
    int top = 0;
    stack[top++] = nodeIndex;
    double sum = 0.0;
    while (top > 0)
    {
        const Node& node = nodes[stack[--top]];
        const double dist = Length(node.center - q);
        if (dist > options.beta * node.radius && node.radius >= 0.0 && dist > 0.0)
        {
            sum += EvalNode(node, q);
            if (stats) ++stats->farNodes;
            continue;
        }
        if (node.left < 0)
        {
            for (int i = node.first; i < node.first + node.count; ++i)
            {
                const Tri& t = tris[order[i]];
                sum += TriangleWinding(q, t.a, t.b, t.c);
            }
            if (stats) stats->exactTris += static_cast<uint64_t>(node.count);
            continue;
        }
        stack[top++] = node.left;
        stack[top++] = node.right;
    }
    return sum;
}

double FastWindingNumber::Query(const Vec3& q) const
{
    return nodes.empty() ? 0.0 : QueryNode(0, q, nullptr);
}

double FastWindingNumber::QueryCounted(const Vec3& q, Stats& stats) const
{
    return nodes.empty() ? 0.0 : QueryNode(0, q, &stats);
}

double FastWindingNumber::QueryExact(const Vec3& q) const
{
    double sum = 0.0;
    for (const Tri& t : tris) sum += TriangleWinding(q, t.a, t.b, t.c);
    return sum;
}

double FastWindingNumber::NearestDistance(const Vec3& q, int& outTri, double& outU, double& outV, double& outW, double maxDistance) const
{
    outTri = -1;
    outU = outV = outW = 0.0;
    if (nodes.empty()) return 1e300;
    double best = maxDistance * maxDistance;
    if (!(best < 1e300)) best = 1e300;
    int stack[128];
    int top = 0;
    stack[top++] = 0;
    while (top > 0)
    {
        const Node& node = nodes[stack[--top]];
        if (node.box.DistanceSq(q) >= best) continue;
        if (node.left < 0)
        {
            for (int i = node.first; i < node.first + node.count; ++i)
            {
                const Tri& t = tris[order[i]];
                double u, v, w;
                const Vec3 c = ClosestPointOnTriangle(q, t.a, t.b, t.c, u, v, w);
                const double d = LengthSq(c - q);
                if (d < best)
                {
                    best = d;
                    outTri = t.source;
                    outU = u; outV = v; outW = w;
                }
            }
            continue;
        }
        // Nearer child last, so it is popped first.
        const double dl = nodes[node.left].box.DistanceSq(q);
        const double dr = nodes[node.right].box.DistanceSq(q);
        if (dl < dr)
        {
            stack[top++] = node.right;
            stack[top++] = node.left;
        }
        else
        {
            stack[top++] = node.left;
            stack[top++] = node.right;
        }
    }
    return outTri < 0 ? 1e300 : std::sqrt(best);
}

double FastWindingNumber::SignedDistance(const Vec3& q, double insideThreshold) const
{
    int tri;
    double u, v, w;
    const double d = NearestDistance(q, tri, u, v, w);
    return Query(q) >= insideThreshold ? -d : d;
}
} // namespace ewspatial
