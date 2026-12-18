// Copyright (c) 2025 EngineWire Contributors

#include "RepairInternal.h"

#include <cmath>
#include <functional>

namespace ewspatial
{
namespace repair
{
bool RemeshShell(const AttributedMesh& source, const RepairOptions& options, double thickness, ShellOutcome& outcome, double& edgeLength)
{
    FastWindingNumber tree(source.AsMesh());
    const Box bb = tree.Bounds();
    const Vec3 size = bb.Size();
    const double longest = std::max(size.x, std::max(size.y, size.z));
    const int resolution = std::max(8, std::min(options.resolution, 512));
    edgeLength = longest / resolution;
    if (!(edgeLength > 0.0))
    {
        outcome.reason = "the shell has no extent";
        return false;
    }
    // Thin sheets need a cell well under the thickness to resolve their two faces.
    if (thickness > 0.0) edgeLength = std::min(edgeLength, thickness / 2.0);
    const double pad = 2.0 * edgeLength + (thickness > 0.0 ? thickness : 0.0);
    Box bounds = bb;
    bounds.min -= Vec3{pad, pad, pad};
    bounds.max += Vec3{pad, pad, pad};
    // Keep the grid within memory: Manifold's lattice holds 2^(1 + sum of ceil(log2(cells + 3)) per axis) doubles, so
    // a grid just past a power of two doubles it. Coarsen until that is at most 2^27 doubles (1 GiB).
    const Vec3 dims = bounds.Size();
    auto latticeLog2 = [&dims](double h) {
        int sum = 1;
        for (int k = 0; k < 3; ++k) sum += static_cast<int>(std::ceil(std::log2(dims[k] / h + 1.0 + 3.0)));
        return sum;
    };
    while (latticeLog2(edgeLength) > 27) edgeLength *= 1.05;
    // A level set at this cell puts some two triangles or more on each cell's area of surface (a thickened sheet has two
    // faces): a shell whose surface alone would make four times maxOutputTriangles is refused before the lattice is
    // built and meshed. The exact count is checked again after.
    {
        const Mesh shape = source.AsMesh();
        double area = 0.0;
        for (size_t t = 0; t < shape.NumTris(); ++t) area += Length(Cross(shape.V(t, 1) - shape.V(t, 0), shape.V(t, 2) - shape.V(t, 0))) * 0.5;
        const double expected = (thickness > 0.0 ? 2.0 : 1.0) * 2.0 * area / (edgeLength * edgeLength);
        if (expected > 4.0 * static_cast<double>(options.maxOutputTriangles))
        {
            outcome.reason = "the remeshed shell would exceed maxOutputTriangles";
            return false;
        }
    }
    std::function<double(const Vec3&)> field;
    if (thickness > 0.0)
    {
        const double band = thickness * 0.5 + 3.0 * edgeLength;
        field = [&tree, thickness, band](const Vec3& p) {
            int tri;
            double u, v, w;
            return thickness * 0.5 - std::min(tree.NearestDistance(p, tri, u, v, w, band), band);
        };
    }
    else
    {
        // Narrow band: the level set needs exact values only next to the surface; farther out, the sign and a
        // distance clamped to the band are enough, and the capped nearest-triangle search prunes most of the tree.
        const double band = 3.0 * edgeLength;
        field = [&tree, band](const Vec3& p) {
            int tri;
            double u, v, w;
            const double d = std::min(tree.NearestDistance(p, tri, u, v, w, band), band);
            // |w|: a soup that faces inward throughout reads -1 inside, and is still a solid.
            const double s = std::fabs(tree.Query(p)) - 0.5;
            const double c = std::min(d, 2.0 * band * std::fabs(s));
            return s >= 0.0 ? c : -c;
        };
    }
    ManifoldResult level = LevelSetMesh(field, bounds, edgeLength, 0.0, options.parallelFor);
    if (!level.ok)
    {
        outcome.reason = "the level set failed: " + level.error;
        return false;
    }
    if (level.mesh.NumTris() == 0)
    {
        outcome.reason = thickness > 0.0 ? "nothing lies within the thickness" : "the winding number finds no inside";
        return false;
    }
    if (level.mesh.NumTris() > options.maxOutputTriangles)
    {
        outcome.reason = "the remeshed shell would exceed maxOutputTriangles";
        return false;
    }
    TransferAttributes(source, tree, level.mesh, options.parallelFor);
    outcome.ok = true;
    outcome.tier = thickness > 0.0 ? "solidify" : "remesh";
    outcome.mesh = std::move(level.mesh);
    return true;
}
bool RemeshWithin(const AttributedMesh& source, const RepairOptions& options, double allowed, double shellThickness, ShellOutcome& outcome,
                  double& edgeLength, double& deviation, double& thicknessUsed)
{
    const Mesh original = source.AsMesh();
    Box bb;
    for (const Vec3& p : source.positions) bb.Add(p);
    const Vec3 size = bb.Size();
    const double longest = std::max(size.x, std::max(size.y, size.z));
    RepairOptions o = options;
    ShellOutcome best;
    double bestDeviation = 1e300, lastEdge = -1.0;
    bool any = false;
    thicknessUsed = 0.0;
    auto consider = [&](ShellOutcome& candidate, double h, double thickness) {
        const Deviation d = MeasureDeviation(original, candidate.mesh, options.parallelFor);
        if (d.max < bestDeviation)
        {
            bestDeviation = d.max;
            best = std::move(candidate);
            edgeLength = h;
            thicknessUsed = thickness;
            any = true;
        }
    };
    for (int resolution = std::max(8, options.resolution);; resolution *= 2)
    {
        o.resolution = resolution;
        ShellOutcome current;
        double h = 0.0;
        const bool remeshed = RemeshShell(source, o, 0.0, current, h);
        if (remeshed)
        {
            if (h == lastEdge) break; // the memory cap allows no finer grid
            lastEdge = h;
            consider(current, h, 0.0);
        }
        else if (!any && shellThickness <= 0.0)
        {
            outcome = std::move(current);
            return false;
        }
        // An open surface that crosses itself (neither capped nor offset exactly) can have its winding-number closure
        // stray from it across an opening bounded by the crossings; a shell around the surface on the same grid,
        // two cells thick, then follows the surface more closely. The closer of the two is kept.
        if (bestDeviation > allowed && shellThickness > 0.0)
        {
            const double t = std::max(shellThickness, 2.0 * longest / resolution);
            ShellOutcome shell;
            double sh = 0.0;
            if (RemeshShell(source, o, t, shell, sh)) consider(shell, sh, t);
        }
        if (bestDeviation <= allowed || resolution * 2 > std::max(options.resolution, options.maxResolution)) break;
        if (any && std::chrono::steady_clock::now() >= options.deadline) break; // out of time: the finest grid made stands
    }
    if (!any)
    {
        outcome.reason = "neither the remesh nor a shell around the surface came out";
        return false;
    }
    outcome = std::move(best);
    outcome.tier = thicknessUsed > 0.0 ? "solidify" : "remesh";
    deviation = bestDeviation;
    return true;
}
} // namespace repair
} // namespace ewspatial
