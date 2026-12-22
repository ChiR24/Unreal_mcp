// Copyright (c) 2025 EngineWire Contributors

#include "McpSpatialCore.h"

#include <chrono>

#include "McpSpatialGuard.h"

#include "ManifoldOps.h"

namespace McpSpatial
{
namespace
{
const TCHAR* const InvalidArgument = TEXT("INVALID_ARGUMENT");

FResult Refused(const FString& Problem, int32 Operand = INDEX_NONE)
{
    FResult Out;
    Out.ErrorCode = InvalidArgument;
    Out.Error = Problem;
    Out.FailedOperand = Operand;
    return Out;
}

FResult Failed()
{
    FResult Out;
    Guard::DescribeCurrentException(Out.ErrorCode, Out.Error);
    return Out;
}

ewspatial::AttributedMesh ToCore(const FMesh& In, const FTransform* Placement = nullptr)
{
    ewspatial::AttributedMesh Out;
    Out.positions.reserve(In.Positions.Num());
    for (const FVector3d& Local : In.Positions)
    {
        const FVector3d P = Placement ? Placement->TransformPosition(Local) : Local;
        Out.positions.push_back({P.X, P.Y, P.Z});
    }
    Out.indices.assign(In.Indices.GetData(), In.Indices.GetData() + In.Indices.Num());
    Out.numCornerProps = In.NumCornerProps;
    Out.cornerProps.assign(In.CornerProps.GetData(), In.CornerProps.GetData() + In.CornerProps.Num());
    Out.triGroup.assign(In.TriGroups.GetData(), In.TriGroups.GetData() + In.TriGroups.Num());
    Out.normalProp = In.NormalProp;
    if (Placement && In.NormalProp >= 0 && In.NumCornerProps >= In.NormalProp + 3)
    {
        // A normal turns by the inverse transpose of the placement: its rotation after the reciprocal of its scale.
        const FVector3d Scale = Placement->GetScale3D();
        const size_t Stride = static_cast<size_t>(In.NumCornerProps);
        for (size_t C = 0; C + Stride <= Out.cornerProps.size(); C += Stride)
        {
            double* N = &Out.cornerProps[C + static_cast<size_t>(In.NormalProp)];
            const FVector3d Turned = Placement->TransformVectorNoScale(FVector3d(N[0] / Scale.X, N[1] / Scale.Y, N[2] / Scale.Z)).GetSafeNormal();
            N[0] = Turned.X, N[1] = Turned.Y, N[2] = Turned.Z;
        }
    }
    return Out;
}

FMesh FromCore(const ewspatial::AttributedMesh& In)
{
    FMesh Out;
    Out.Positions.Reserve(static_cast<int32>(In.positions.size()));
    for (const ewspatial::Vec3& P : In.positions) Out.Positions.Add(FVector3d(P.x, P.y, P.z));
    Out.Indices.Append(In.indices.data(), static_cast<int32>(In.indices.size()));
    Out.NumCornerProps = In.numCornerProps;
    Out.CornerProps.Append(In.cornerProps.data(), static_cast<int32>(In.cornerProps.size()));
    Out.TriGroups.Append(In.triGroup.data(), static_cast<int32>(In.triGroup.size()));
    Out.NormalProp = In.normalProp;
    return Out;
}

FTopology FromCore(const ewspatial::TopologyReport& R)
{
    FTopology T;
    T.Vertices = static_cast<int32>(R.vertices);
    T.Triangles = static_cast<int32>(R.triangles);
    T.Edges = static_cast<int32>(R.edges);
    T.BoundaryEdges = static_cast<int32>(R.boundaryEdges);
    T.NonManifoldEdges = static_cast<int32>(R.nonManifoldEdges);
    T.InconsistentEdges = static_cast<int32>(R.inconsistentEdges);
    T.DegenerateTriangles = static_cast<int32>(R.degenerateTriangles);
    T.ZeroAreaTriangles = static_cast<int32>(R.zeroAreaTriangles);
    T.DuplicateTriangles = static_cast<int32>(R.duplicateTriangles);
    T.NonManifoldVertices = static_cast<int32>(R.nonManifoldVertices);
    T.Components = static_cast<int32>(R.components);
    T.BoundaryLoops = static_cast<int32>(R.boundaryLoops);
    T.SelfIntersections = static_cast<int32>(R.selfIntersections);
    T.bSelfIntersectionsChecked = R.selfIntersectionsChecked;
    T.Volume = R.volume;
    T.Area = R.area;
    T.Genus = R.genus;
    T.bClosed = R.closed;
    T.bOriented = R.oriented;
    T.bManifold = R.Manifold() && (!R.selfIntersectionsChecked || R.selfIntersections == 0);
    return T;
}

FResult FromCore(const ewspatial::ManifoldResult& R)
{
    FResult Out;
    Out.bOk = R.ok;
    Out.ErrorCode = UTF8_TO_TCHAR(R.errorCode.c_str());
    Out.Error = UTF8_TO_TCHAR(R.error.c_str());
    Out.FailedOperand = R.failedOperand;
    Out.Mesh = FromCore(R.mesh);
    Out.TriOperand.Append(R.triOperand.data(), static_cast<int32>(R.triOperand.size()));
    Out.Volume = R.volume;
    Out.SurfaceArea = R.surfaceArea;
    Out.Genus = R.genus;
    Out.Shells = static_cast<int32>(R.shells);
    Out.Seconds = R.seconds;
    return Out;
}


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
    const bool bOk = ewspatial::RepairToManifold(ToCore(Input), O, Out, R);
    const bool bOutOfTime = Options.BudgetSeconds > 0.0 && std::chrono::steady_clock::now() >= O.deadline;
    Output = FromCore(Out);
    Report = FRepairReport();
    Report.Before = FromCore(R.before);
    Report.After = FromCore(R.after);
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

FTopology Analyze(const FMesh& Mesh, double WeldTolerance, bool bCheckSelfIntersections, const std::atomic<bool>* Stop)
{
    const FString Problem = Guard::MeshProblem(Mesh, false);
    if (!Problem.IsEmpty())
    {
        FTopology Out;
        Out.ErrorCode = InvalidArgument;
        Out.Error = Problem;
        return Out;
    }
    try
    {
        const ewspatial::AttributedMesh Core = ToCore(Mesh);
        return FromCore(ewspatial::AnalyzeTopology(Core.AsMesh(), WeldTolerance, bCheckSelfIntersections, Guard::ParallelFor, Stop));
    }
    catch (...)
    {
        FTopology Out;
        Guard::DescribeCurrentException(Out.ErrorCode, Out.Error);
        return Out;
    }
}

FResult Validate(const FMesh& Mesh)
{
    const FString Problem = Guard::MeshProblem(Mesh, true);
    if (!Problem.IsEmpty()) return Refused(Problem);
    try
    {
        return FromCore(ewspatial::ValidateManifold(ToCore(Mesh)));
    }
    catch (...)
    {
        return Failed();
    }
}

FResult Boolean(TArrayView<const FBoolOperand> Operands, double Tolerance)
{
    for (int32 I = 0; I < Operands.Num(); ++I)
    {
        // A missing mesh is refused, not read as an empty one: a subtraction of nothing would quietly change nothing.
        const FString Problem = Operands[I].Mesh ? Guard::MeshProblem(*Operands[I].Mesh, true) : FString(TEXT("no mesh was given"));
        if (!Problem.IsEmpty()) return Refused(FString::Printf(TEXT("operand %d: %s"), I, *Problem), I);
        const FTransform* Placement = Operands[I].Placement;
        const FVector3d Scale = Placement ? Placement->GetScale3D() : FVector3d::OneVector;
        if (Placement && (Placement->ContainsNaN() || Scale.X <= 0.0 || Scale.Y <= 0.0 || Scale.Z <= 0.0))
            return Refused(FString::Printf(TEXT("operand %d: its placement is not finite or does not keep the winding (every scale axis positive)"), I), I);
    }
    try
    {
        std::vector<ewspatial::AttributedMesh> Meshes;
        Meshes.reserve(Operands.Num());
        for (const FBoolOperand& Operand : Operands) Meshes.push_back(Operand.Mesh ? ToCore(*Operand.Mesh, Operand.Placement) : ewspatial::AttributedMesh());
        std::vector<ewspatial::BoolOperand> Core;
        for (int32 I = 0; I < Operands.Num(); ++I)
        {
            ewspatial::BoolOperand O;
            O.mesh = &Meshes[static_cast<size_t>(I)];
            O.op = Operands[I].Op == EBoolOp::Union ? ewspatial::BoolOp::Union
                 : Operands[I].Op == EBoolOp::Difference ? ewspatial::BoolOp::Difference : ewspatial::BoolOp::Intersection;
            Core.push_back(O);
        }
        return FromCore(ewspatial::Boolean(Core, Tolerance));
    }
    catch (...)
    {
        return Failed();
    }
}

FResult SelfUnion(const FMesh& Mesh)
{
    const FString Problem = Guard::MeshProblem(Mesh, true);
    if (!Problem.IsEmpty()) return Refused(Problem, 0);
    try
    {
        return FromCore(ewspatial::SelfUnion(ToCore(Mesh)));
    }
    catch (...)
    {
        return Failed();
    }
}

bool Repair(const FMesh& Input, const FRepairOptions& Options, FMesh& Output, FRepairReport& Report)
{
    const FString Problem = Guard::MeshProblem(Input, true);
    if (!Problem.IsEmpty())
    {
        Output = FMesh();
        Report = FRepairReport();
        Report.ErrorCode = InvalidArgument;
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
