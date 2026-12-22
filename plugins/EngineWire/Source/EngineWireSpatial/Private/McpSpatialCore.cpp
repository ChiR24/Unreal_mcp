// Copyright (c) 2025 EngineWire Contributors

#include "McpSpatialCore.h"

#include "McpSpatialConvert.h"
#include "McpSpatialGuard.h"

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
        const ewspatial::AttributedMesh Core = Convert::ToCore(Mesh);
        return Convert::FromCore(ewspatial::AnalyzeTopology(Core.AsMesh(), WeldTolerance, bCheckSelfIntersections, Guard::ParallelFor, Stop));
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
        return Convert::FromCore(ewspatial::ValidateManifold(Convert::ToCore(Mesh)));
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
        for (const FBoolOperand& Operand : Operands) Meshes.push_back(Operand.Mesh ? Convert::ToCore(*Operand.Mesh, Operand.Placement) : ewspatial::AttributedMesh());
        std::vector<ewspatial::BoolOperand> Core;
        for (int32 I = 0; I < Operands.Num(); ++I)
        {
            ewspatial::BoolOperand O;
            O.mesh = &Meshes[static_cast<size_t>(I)];
            O.op = Operands[I].Op == EBoolOp::Union ? ewspatial::BoolOp::Union
                 : Operands[I].Op == EBoolOp::Difference ? ewspatial::BoolOp::Difference : ewspatial::BoolOp::Intersection;
            Core.push_back(O);
        }
        return Convert::FromCore(ewspatial::Boolean(Core, Tolerance));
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
        return Convert::FromCore(ewspatial::SelfUnion(Convert::ToCore(Mesh)));
    }
    catch (...)
    {
        return Failed();
    }
}
} // namespace McpSpatial
