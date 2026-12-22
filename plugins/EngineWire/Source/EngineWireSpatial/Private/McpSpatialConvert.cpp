// Copyright (c) 2025 EngineWire Contributors

#include "McpSpatialConvert.h"

namespace McpSpatial::Convert
{
ewspatial::AttributedMesh ToCore(const FMesh& In, const FTransform* Placement)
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
} // namespace McpSpatial::Convert
