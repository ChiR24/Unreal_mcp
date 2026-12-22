// Copyright (c) 2025 EngineWire Contributors
//
// Repair (McpSpatialCore.h) over the core's repair to a manifold.

#include "McpSpatialCore.h"

#include <chrono>

#include "McpSpatialConvert.h"
#include "McpSpatialGuard.h"

namespace McpSpatial
{
namespace
{
// Repair on a sound mesh; it may throw (an allocation that fails), which Repair catches.
bool RepairCore(const FMesh& Input, const FRepairOptions& Options, FMesh& Output, FRepairReport& Report)
{
    ewspatial::RepairOptions O;
    O.mode = Options.Mode == ERepairMode::Exact ? ewspatial::RepairOptions::Mode::Exact
           : Options.Mode == ERepairMode::Remesh ? ewspatial::RepairOptions::Mode::Remesh : ewspatial::RepairOptions::Mode::Auto;
    O.weldTolerance = Options.WeldTolerance;
    O.fillHoles = Options.bFillHoles;
    O.resolution = Options.Resolution;
    O.maxResolution = Options.MaxResolution;
    O.deviationTolerance = Options.DeviationTolerance;
    O.solidifyThickness = Options.SolidifyThickness;
    O.unionShells = Options.bUnionShells;
    O.checkSelfIntersections = Options.bCheckSelfIntersections;
    O.maxOutputTriangles = static_cast<size_t>(FMath::Max(1, Options.MaxOutputTriangles));
    O.parallelFor = Guard::ParallelFor;
    if (Options.BudgetSeconds > 0.0)
        O.deadline = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(Options.BudgetSeconds));
    ewspatial::AttributedMesh Out;
    ewspatial::RepairReport R;
    const bool bOk = ewspatial::RepairToManifold(Convert::ToCore(Input), O, Out, R);
    const bool bOutOfTime = Options.BudgetSeconds > 0.0 && std::chrono::steady_clock::now() >= O.deadline;
    Output = Convert::FromCore(Out);
    Report = FRepairReport();
    Report.Before = Convert::FromCore(R.before);
    Report.After = Convert::FromCore(R.after);
    Report.Tier = UTF8_TO_TCHAR(R.tier.c_str());
    for (const ewspatial::ShellRepair& S : R.shells)
        Report.Shells.Add({UTF8_TO_TCHAR(S.tier.c_str()), static_cast<int32>(S.triangles), UTF8_TO_TCHAR(S.reason.c_str())});
    Report.WeldedVertices = static_cast<int32>(R.weldedVertices);
    Report.RemovedDegenerate = static_cast<int32>(R.removedDegenerate);
    Report.RemovedDuplicate = static_cast<int32>(R.removedDuplicate);
    Report.SplitVertices = static_cast<int32>(R.splitVertices);
    Report.FlippedTriangles = static_cast<int32>(R.flippedTriangles);
    Report.HolesFilled = static_cast<int32>(R.holesFilled);
    Report.DroppedShells = static_cast<int32>(R.droppedShells);
    Report.RemeshEdgeLength = R.remeshEdgeLength;
    Report.bOutOfTime = bOutOfTime;
    Report.SolidifyThickness = R.solidifyThickness;
    Report.MaxDeviation = R.maxDeviation;
    Report.MeanDeviation = R.meanDeviation;
    Report.MaxClosure = R.maxClosure;
    Report.Diagonal = R.diagonal;
    Report.bWithinTolerance = R.withinTolerance;
    Report.bOk = R.ok && bOk;
    Report.ErrorCode = UTF8_TO_TCHAR(R.errorCode.c_str());
    Report.Error = UTF8_TO_TCHAR(R.error.c_str());
    Report.Seconds = R.seconds;
    return Report.bOk;
}
} // namespace

bool Repair(const FMesh& Input, const FRepairOptions& Options, FMesh& Output, FRepairReport& Report)
{
    const FString Problem = Guard::MeshProblem(Input, true);
    if (!Problem.IsEmpty())
    {
        Output = FMesh();
        Report = FRepairReport();
        Report.ErrorCode = TEXT("INVALID_ARGUMENT");
        Report.Error = Problem;
        return false;
    }
    try
    {
        return RepairCore(Input, Options, Output, Report);
    }
    catch (...)
    {
        Output = FMesh();
        Report = FRepairReport();
        Guard::DescribeCurrentException(Report.ErrorCode, Report.Error);
        return false;
    }
}
} // namespace McpSpatial
