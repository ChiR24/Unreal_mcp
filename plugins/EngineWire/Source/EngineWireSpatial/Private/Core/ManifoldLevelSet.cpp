// Copyright (c) 2025 EngineWire Contributors

#include "ManifoldOps.h"

#include "ManifoldConvert.h"
#include "SafeSimplify.h"

#include <cmath>
#include <exception>
#include <map>

namespace ewspatial
{
ManifoldResult LevelSetMesh(const std::function<double(const Vec3&)>& field, const Box& bounds, double edgeLength,
                            double level, const ParallelForFn& parallelFor)
{
    using manifold::Manifold;
    using namespace detail;
    ManifoldResult r;
    const double start = Now();
    if (!bounds.Valid() || !(edgeLength > 0.0))
    {
        r.errorCode = "INVALID_ARGUMENT";
        r.error = "empty bounds or edge length";
        return r;
    }
    // Manifold::LevelSet samples a body-centred lattice serially. The same lattice (its gridSize, spacing and
    // offsets, copied from sdf.cpp) is sampled here first, in parallel; lattice queries then read the cache and only
    // the surface root-finding calls the field directly.
    const Vec3 dim = bounds.Size();
    const int gx = static_cast<int>(dim.x / edgeLength + 1.0), gy = static_cast<int>(dim.y / edgeLength + 1.0),
              gz = static_cast<int>(dim.z / edgeLength + 1.0);
    if (gx < 2 || gy < 2 || gz < 2)
    {
        r.errorCode = "INVALID_ARGUMENT";
        r.error = "the bounds are thinner than one cell";
        return r;
    }
    const Vec3 spacing{dim.x / (gx - 1), dim.y / (gy - 1), dim.z / (gz - 1)};
    const Vec3 origin = bounds.min;
    const size_t nx = static_cast<size_t>(gx) + 1, ny = static_cast<size_t>(gy) + 1, nz = static_cast<size_t>(gz) + 1;
    const size_t perW = nx * ny * nz;
    if (perW * 2 > 400000000ull)
    {
        r.errorCode = "RESULT_TOO_LARGE";
        r.error = "the level-set grid would be too large";
        return r;
    }
    // Everything that allocates is inside: the lattice cache can be a large share of memory near the grid cap, and an
    // allocation that fails is reported, not thrown out of the spatial core.
    try
    {
        std::vector<double> cache(perW * 2);
        auto latticePos = [&](size_t x, size_t y, size_t z, int w) {
            const double off = w == 1 ? 0.0 : -0.5;
            return Vec3{origin.x + spacing.x * (static_cast<double>(x) + off), origin.y + spacing.y * (static_cast<double>(y) + off),
                        origin.z + spacing.z * (static_cast<double>(z) + off)};
        };
        parallelFor(perW * 2, [&](size_t i) {
            const int w = i >= perW ? 1 : 0;
            const size_t j = i - static_cast<size_t>(w) * perW;
            const size_t x = j / (ny * nz), y = (j / nz) % ny, z = j % nz;
            cache[i] = field(latticePos(x, y, z, w));
        });
        auto lookup = [&](const manifold::vec3& p) -> double {
            const Vec3 q{p.x, p.y, p.z};
            for (int w = 1; w >= 0; --w)
            {
                const double off = w == 1 ? 0.0 : 0.5;
                const double fx = (q.x - origin.x) / spacing.x + off, fy = (q.y - origin.y) / spacing.y + off,
                             fz = (q.z - origin.z) / spacing.z + off;
                const double rx = std::round(fx), ry = std::round(fy), rz = std::round(fz);
                if (rx < 0 || ry < 0 || rz < 0 || rx >= nx || ry >= ny || rz >= nz) continue;
                const Vec3 lp = latticePos(static_cast<size_t>(rx), static_cast<size_t>(ry), static_cast<size_t>(rz), w);
                if (std::fabs(lp.x - q.x) <= 1e-9 * spacing.x && std::fabs(lp.y - q.y) <= 1e-9 * spacing.y &&
                    std::fabs(lp.z - q.z) <= 1e-9 * spacing.z)
                    return cache[static_cast<size_t>(w) * perW + (static_cast<size_t>(rx) * ny + static_cast<size_t>(ry)) * nz + static_cast<size_t>(rz)];
            }
            return field(q);
        };
        manifold::Box box(manifold::vec3(bounds.min.x, bounds.min.y, bounds.min.z), manifold::vec3(bounds.max.x, bounds.max.y, bounds.max.z));
        // Snapping off: Manifold's snap moves lattice points onto the surface with a bound that holds for smooth fields
        // only, and on a distance field with creases it folds the surface through itself. Unsnapped, each triangle
        // stays in its own tetrahedron and the surface cannot cross itself.
        Manifold m = Manifold::LevelSet(lookup, box, edgeLength, level, edgeLength * 0.02, false, false);
        std::map<uint32_t, RunSource> none;
        if (m.Status() == Manifold::Error::NoError)
        {
            // The lattice puts vertices every cell even on flat faces. Decimate within a tenth of a cell, keeping the
            // surface closed, manifold and free of crossings (Manifold's own Simplify can fold it).
            ManifoldResult raw;
            FillResult(m, 0, -1, none, raw);
            Mesh mesh;
            mesh.positions = std::move(raw.mesh.positions);
            mesh.indices = std::move(raw.mesh.indices);
            SimplifyWithoutCrossing(mesh, edgeLength * 0.1);
            AttributedMesh simplified;
            simplified.positions = std::move(mesh.positions);
            simplified.indices = std::move(mesh.indices);
            m = Manifold(ToMeshGL(simplified, 0, none));
        }
        FillResult(m, 0, -1, none, r);
    }
    catch (...)
    {
        r.ok = false;
        DescribeCurrentException(r.errorCode, r.error);
    }
    r.seconds = Now() - start;
    return r;
}
} // namespace ewspatial
