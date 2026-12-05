// Copyright (c) 2025 EngineWire Contributors

// Inside/outside of placed actors' geometry by fast winding number, and area-weighted surface samples.

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Algo/BinarySearch.h"
#include "Materials/MaterialInterface.h"
#include "Math/RandomStream.h"

bool FMcpContainment::Build(AActor* Actor, FString& OutError)
{
    McpSpatial::FMesh Mesh;
    TArray<UMaterialInterface*> Materials;
    if (!McpSpatialMeshes::ReadActor(Actor, Mesh, Materials, OutError)) return false;
    return Build(Mesh);
}

bool FMcpContainment::Build(const McpSpatial::FMesh& WorldMesh)
{
    Tree.Build(WorldMesh.Positions, WorldMesh.Indices);
    return !Tree.IsEmpty();
}

double FMcpContainment::FractionInside(const McpSpatial::FMesh& Other, int32 SampleCount, double Threshold) const
{
    const TArray<FVector3d> Samples = McpSampleSurface(Other, SampleCount);
    if (Samples.Num() == 0) return 0.0;
    TArray<double> W;
    W.SetNumZeroed(Samples.Num());
    Tree.QueryMany(Samples, W);
    int32 Inside = 0;
    for (double V : W) Inside += FMath::Abs(V) >= Threshold ? 1 : 0;
    return static_cast<double>(Inside) / Samples.Num();
}

double FMcpContainment::Distance(const FVector& WorldPoint) const
{
    int32 Tri;
    FVector3d Bary;
    return Tree.NearestDistance(FVector3d(WorldPoint), Tri, Bary);
}

FBox FMcpContainment::Bounds() const
{
    const FBox3d B = Tree.Bounds();
    return FBox(FVector(B.Min), FVector(B.Max));
}

TArray<FVector3d> McpSampleSurface(const McpSpatial::FMesh& Mesh, int32 Count)
{
    TArray<FVector3d> Out;
    const int32 Tris = Mesh.NumTriangles();
    if (Tris == 0 || Count <= 0) return Out;
    TArray<double> Cdf;
    Cdf.SetNumUninitialized(Tris);
    double Total = 0.0;
    for (int32 T = 0; T < Tris; ++T)
    {
        const FVector3d& A = Mesh.Positions[Mesh.Indices[T * 3]];
        const FVector3d& B = Mesh.Positions[Mesh.Indices[T * 3 + 1]];
        const FVector3d& C = Mesh.Positions[Mesh.Indices[T * 3 + 2]];
        Total += 0.5 * FVector3d::CrossProduct(B - A, C - A).Size();
        Cdf[T] = Total;
    }
    if (!(Total > 0.0)) return Out;
    FRandomStream Random(0x5EED);
    Out.Reserve(Count);
    for (int32 I = 0; I < Count; ++I)
    {
        const double Pick = Random.FRand() * Total;
        int32 T = Algo::LowerBound(Cdf, Pick);
        T = FMath::Clamp(T, 0, Tris - 1);
        double U = Random.FRand(), V = Random.FRand();
        if (U + V > 1.0)
        {
            U = 1.0 - U;
            V = 1.0 - V;
        }
        const FVector3d& A = Mesh.Positions[Mesh.Indices[T * 3]];
        const FVector3d& B = Mesh.Positions[Mesh.Indices[T * 3 + 1]];
        const FVector3d& C = Mesh.Positions[Mesh.Indices[T * 3 + 2]];
        Out.Add(A + (B - A) * U + (C - A) * V);
    }
    return Out;
}

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
