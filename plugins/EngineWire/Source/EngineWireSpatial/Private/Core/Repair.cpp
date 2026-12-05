// Copyright (c) 2025 EngineWire Contributors

#include "ManifoldConvert.h"
#include "RepairInternal.h"

#include <cmath>

namespace ewspatial
{
bool RepairToManifold(const AttributedMesh& input, const RepairOptions& options, AttributedMesh& output, RepairReport& report)
{
    using detail::Now;
    using namespace repair;
    const double start = Now();
    report = RepairReport();
    const int numProps = input.numCornerProps;
    const int normalProp = input.normalProp;
    Box bounds;
    for (const Vec3& p : input.positions) bounds.Add(p);
    const double diag = bounds.Diagonal();
    const double tolerance = options.weldTolerance >= 0.0 ? options.weldTolerance : 1e-6 * diag;
    report.before = AnalyzeTopology(input.AsMesh(), tolerance, options.checkSelfIntersections, options.parallelFor);
    if (input.NumTris() == 0)
    {
        report.errorCode = "EMPTY_MESH";
        report.error = "the mesh has no triangles";
        report.seconds = Now() - start;
        return false;
    }

    if (options.mode != RepairOptions::Mode::Remesh && report.before.Manifold() && report.before.volume > 0.0 &&
        (!report.before.selfIntersectionsChecked || report.before.selfIntersections == 0))
    {
        const ManifoldResult valid = ValidateManifold(input);
        if (valid.ok)
        {
            output = input;
            report.tier = "already_manifold";
            report.after = report.before;
            report.ok = true;
            report.shells.push_back({"already_manifold", input.NumTris(), ""});
            report.seconds = Now() - start;
            return true;
        }
    }

    // Weld, then drop degenerate and repeated triangles; then close or rebuild each shell.
    WorkMesh work;
    Prepare(input, tolerance, work, report);
    std::vector<Vec3>& positions = work.positions;
    std::vector<double>& pool = work.pool;
    std::vector<std::vector<WorkTri>> shells = SplitShells(work);

    // Shells the exact pass closes are kept as they are. An open surface whose opening cannot be capped cleanly (a
    // terrain with no skirt, a floor, a bowl whose rim the cap would cut) is thickened along its normals, which keeps
    // its surface where a winding-number remesh would span the opening with a membrane. The rest are rebuilt
    // together, in one grid over all of them: per shell, a model of many cards or pieces would cost one grid each.
    const double thickness = options.solidifyThickness >= 0.0 ? options.solidifyThickness : 1e-3 * diag;
    const double allowed = options.deviationTolerance * diag;
    std::vector<AttributedMesh> repaired;
    std::string worst = "exact";
    double edgeLength = 0.0, thicknessUsed = 0.0;
    std::vector<WorkTri> solids, sheets;
    std::vector<std::pair<size_t, std::string>> solidShells, sheetShells; // triangles, why the exact pass did not
    std::vector<std::vector<WorkTri>> sheetParts; // each open sheet on its own, for the exact thickening
    auto noteWorst = [&worst](const std::string& tier) {
        auto rank = [](const std::string& t) { return t == "solidify" ? 3 : t == "remesh" ? 2 : 1; };
        if (rank(tier) > rank(worst)) worst = tier;
    };
    for (std::vector<WorkTri>& shell : shells)
    {
        ShellOutcome outcome;
        // What the exact pass counts is kept only when it succeeds: a shell it gives up on is remeshed, and the splits,
        // flips and fills it made along the way are thrown away with it.
        const size_t splitBefore = report.splitVertices, flippedBefore = report.flippedTriangles, holesBefore = report.holesFilled;
        const bool exact = options.mode != RepairOptions::Mode::Remesh &&
            ExactShell(positions, shell, pool, numProps, normalProp, options, report, outcome);
        if (!exact)
        {
            report.splitVertices = splitBefore;
            report.flippedTriangles = flippedBefore;
            report.holesFilled = holesBefore;
        }
        if (exact)
        {
            report.shells.push_back({outcome.tier, shell.size(), outcome.reason});
            repaired.push_back(std::move(outcome.mesh));
            continue;
        }
        if (options.mode == RepairOptions::Mode::Exact)
        {
            report.shells.push_back({"failed", shell.size(), outcome.reason});
            report.errorCode = "NOT_REPAIRABLE_EXACTLY";
            report.error = "a shell could not be closed without remeshing: " + outcome.reason;
            report.seconds = Now() - start;
            report.after = report.before;
            return false;
        }
        const bool sheet = outcome.reason.find("no volume") != std::string::npos;
        if (sheet)
        {
            sheetParts.push_back(shell);
            sheetShells.push_back({shell.size(), outcome.reason});
            continue;
        }
        if (options.mode == RepairOptions::Mode::Auto && thickness > 0.0 && HasRim(shell))
        {
            ShellOutcome slab;
            if (ThickenSheet(positions, shell, pool, numProps, normalProp, thickness, options, slab))
            {
                report.shells.push_back({"solidify", shell.size(), outcome.reason + "; an open surface, thickened along its normals"});
                repaired.push_back(std::move(slab.mesh));
                thicknessUsed = std::max(thicknessUsed, thickness);
                noteWorst("solidify");
                continue;
            }
        }
        solids.insert(solids.end(), shell.begin(), shell.end());
        solidShells.push_back({shell.size(), outcome.reason});
    }
    auto fail = [&](const std::string& code, const std::string& why) {
        report.errorCode = code;
        report.error = why;
        report.seconds = Now() - start;
        report.after = report.before;
        return false;
    };
    std::vector<std::pair<size_t, std::string>> gridShells; // what the level-set solidify takes
    if (!solids.empty())
    {
        ShellOutcome remesh;
        double h = 0.0, deviation = 0.0, shellThickness = 0.0;
        const AttributedMesh pooled = Assemble(positions, solids, pool, numProps, normalProp);
        if (RemeshWithin(pooled, options, allowed, thickness > 0.0 && HasRim(solids) ? thickness : 0.0, remesh, h, deviation, shellThickness))
        {
            const std::string how = remesh.tier;
            for (const auto& s : solidShells)
                report.shells.push_back({how, s.first, how == "remesh" ? s.second : s.second + "; its winding-number closure strayed from the open surface, so it became a shell around it"});
            edgeLength = std::max(edgeLength, h);
            thicknessUsed = std::max(thicknessUsed, shellThickness);
            noteWorst(how);
            repaired.push_back(std::move(remesh.mesh));
        }
        else
        {
            // Nothing enclosed after all: thicken them on the grid with the sheets.
            sheets.insert(sheets.end(), solids.begin(), solids.end());
            for (auto s : solidShells) gridShells.push_back({s.first, s.second + "; " + remesh.reason});
        }
    }
    if (!sheetParts.empty() || !sheets.empty())
    {
        if (thickness == 0.0)
        {
            for (const auto& s : sheetShells) report.shells.push_back({"dropped", s.first, s.second});
            for (const auto& s : gridShells) report.shells.push_back({"dropped", s.first, s.second});
            report.droppedShells += sheetShells.size() + gridShells.size();
        }
        else
        {
            // Each sheet is first offset to both sides along its normals (exact); one that will not offset cleanly
            // is solidified on the grid with the rest, at least two grid cells thick so the grid resolves it.
            for (size_t i = 0; i < sheetParts.size(); ++i)
            {
                ShellOutcome slab;
                if (ThickenSheet(positions, sheetParts[i], pool, numProps, normalProp, thickness, options, slab))
                {
                    report.shells.push_back({"solidify", sheetShells[i].first, sheetShells[i].second + "; thickened along its normals"});
                    repaired.push_back(std::move(slab.mesh));
                    thicknessUsed = std::max(thicknessUsed, thickness);
                    noteWorst("solidify");
                    continue;
                }
                sheets.insert(sheets.end(), sheetParts[i].begin(), sheetParts[i].end());
                gridShells.push_back({sheetShells[i].first, sheetShells[i].second + "; " + slab.reason});
            }
            if (!sheets.empty())
            {
                const AttributedMesh original = Assemble(positions, sheets, pool, numProps, normalProp);
                Box sb;
                for (const Vec3& p : original.positions) sb.Add(p);
                const Vec3 sz = sb.Size();
                const double gridThickness = std::max(thickness, 2.0 * std::max(sz.x, std::max(sz.y, sz.z)) / std::max(8, options.resolution));
                ShellOutcome solid;
                double h = 0.0;
                if (!RemeshShell(original, options, gridThickness, solid, h))
                {
                    for (const auto& s : gridShells) report.shells.push_back({"failed", s.first, s.second + "; " + solid.reason});
                    return fail("REPAIR_FAILED", "a shell could not be repaired: " + gridShells.front().second + "; " + solid.reason);
                }
                for (const auto& s : gridShells) report.shells.push_back({"solidify", s.first, s.second + "; solidified on the grid"});
                edgeLength = std::max(edgeLength, h);
                thicknessUsed = std::max(thicknessUsed, gridThickness);
                noteWorst("solidify");
                repaired.push_back(std::move(solid.mesh));
            }
        }
    }
    report.solidifyThickness = thicknessUsed;
    report.remeshEdgeLength = edgeLength;
    if (repaired.empty())
    {
        report.errorCode = "NOTHING_ENCLOSED";
        report.error = "every shell is an open sheet with no volume; give solidifyThickness to thicken them";
        report.seconds = Now() - start;
        report.after = report.before;
        return false;
    }

    // One solid: shells that pass through each other are unioned.
    if (repaired.size() == 1) output = std::move(repaired[0]);
    else
    {
        std::vector<BoolOperand> operands;
        for (const AttributedMesh& m : repaired) operands.push_back({&m, BoolOp::Union});
        if (options.unionShells)
        {
            ManifoldResult joined = Boolean(operands);
            if (!joined.ok)
            {
                report.errorCode = "UNION_FAILED";
                report.error = "the repaired shells could not be unioned: " + joined.error;
                report.seconds = Now() - start;
                report.after = report.before;
                return false;
            }
            output = std::move(joined.mesh);
        }
        else
        {
            output = AttributedMesh();
            output.numCornerProps = numProps;
            output.normalProp = normalProp;
            for (const AttributedMesh& m : repaired)
            {
                const int32_t base = static_cast<int32_t>(output.positions.size());
                output.positions.insert(output.positions.end(), m.positions.begin(), m.positions.end());
                for (int32_t i : m.indices) output.indices.push_back(base + i);
                output.cornerProps.insert(output.cornerProps.end(), m.cornerProps.begin(), m.cornerProps.end());
                for (size_t t = 0; t < m.NumTris(); ++t)
                {
                    output.triGroup.push_back(m.Group(t));
                    output.triClosure.push_back(m.Closure(t) ? 1 : 0);
                }
            }
        }
    }
    report.tier = worst;

    {
        Mesh original;
        original.positions = work.positions;
        for (const WorkTri& t : work.tris) original.indices.insert(original.indices.end(), {t.v[0], t.v[1], t.v[2]});
        const Deviation dev = MeasureDeviation(original, output, options.parallelFor);
        report.maxDeviation = dev.max;
        report.meanDeviation = dev.mean;
        report.maxClosure = dev.closure;
        report.diagonal = diag;
        report.withinTolerance = dev.max <= allowed;
    }
    report.after = AnalyzeTopology(output.AsMesh(), -1.0, options.checkSelfIntersections, options.parallelFor);
    const ManifoldResult check = ValidateManifold(output);
    report.ok = check.ok && report.after.Manifold() &&
                (!report.after.selfIntersectionsChecked || report.after.selfIntersections == 0 || !options.unionShells);
    if (!report.ok)
    {
        report.errorCode = "REPAIR_INCOMPLETE";
        report.error = check.ok ? "the result still has topology defects" : "Manifold refused the result: " + check.error;
    }
    report.seconds = Now() - start;
    return report.ok;
}
} // namespace ewspatial
