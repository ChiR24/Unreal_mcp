// Copyright (c) 2025 EngineWire Contributors
//
// Plain C++17 geometry for the spatial core. Nothing here includes an engine header, so the winding numbers, the
// repair and the Manifold bridge build and test the same inside and outside Unreal.

#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ewspatial
{
/** A caller's stop flag (null: never stops). A core function given one checks it as it goes and, once it is set, throws
 *  Stopped: the McpSpatialCore.h functions catch it, so a stopped pass never hands back a partial result as a whole one. */
using StopFlag = const std::atomic<bool>*;
struct Stopped
{
};
inline void CheckStop(StopFlag stop)
{
    if (stop && stop->load(std::memory_order_relaxed)) throw Stopped();
}

struct Vec3
{
    double x = 0.0, y = 0.0, z = 0.0;
    Vec3() = default;
    Vec3(double X, double Y, double Z) : x(X), y(Y), z(Z) {}
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
    double& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3 operator-() const { return {-x, -y, -z}; }
};

inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
inline double LengthSq(const Vec3& a) { return Dot(a, a); }
inline Vec3 Min(const Vec3& a, const Vec3& b) { return {std::fmin(a.x, b.x), std::fmin(a.y, b.y), std::fmin(a.z, b.z)}; }
inline Vec3 Max(const Vec3& a, const Vec3& b) { return {std::fmax(a.x, b.x), std::fmax(a.y, b.y), std::fmax(a.z, b.z)}; }

struct Box
{
    Vec3 min{1e300, 1e300, 1e300};
    Vec3 max{-1e300, -1e300, -1e300};
    void Add(const Vec3& p) { min = Min(min, p); max = Max(max, p); }
    void Add(const Box& b) { min = Min(min, b.min); max = Max(max, b.max); }
    bool Valid() const { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
    Vec3 Center() const { return (min + max) * 0.5; }
    Vec3 Size() const { return max - min; }
    double Diagonal() const { return Valid() ? Length(max - min) : 0.0; }
    double DistanceSq(const Vec3& p) const
    {
        double d = 0.0;
        for (int i = 0; i < 3; ++i)
        {
            const double v = p[i] < min[i] ? min[i] - p[i] : (p[i] > max[i] ? p[i] - max[i] : 0.0);
            d += v * v;
        }
        return d;
    }
};

/** A triangle mesh or soup: positions and index triples, each triple counter-clockwise seen from outside. */
struct Mesh
{
    std::vector<Vec3> positions;
    std::vector<int32_t> indices; // 3 per triangle
    size_t NumTris() const { return indices.size() / 3; }
    Vec3 V(size_t tri, int corner) const { return positions[static_cast<size_t>(indices[tri * 3 + corner])]; }
    Box Bounds() const
    {
        Box b;
        for (const Vec3& p : positions) b.Add(p);
        return b;
    }
};

/** Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5), with its barycentrics. */
Vec3 ClosestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, double& u, double& v, double& w);

/**
 * The signed solid angle triangle abc subtends at p, over 4 pi: the triangle's exact winding number contribution
 * (Van Oosterom and Strackee 1983, tan(Omega/2) = det / (abc + (a.b)c + (b.c)a + (c.a)b)).
 */
double TriangleWinding(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c);
} // namespace ewspatial
