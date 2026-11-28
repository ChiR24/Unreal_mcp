// Copyright (c) 2025 EngineWire Contributors
//
// Launch sites (McpWeather.h): each surface triangle cut to the site size, then cut again where the exposure its corners
// and middle see differs (Fearing's importance-driven refinement), each piece one site carrying its exposure.

#include "Weather/McpWeather.h"

#include "Async/ParallelFor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/ThreadSafeCounter.h"
#include "StaticMeshResources.h"

namespace McpWeather
{
namespace
{
struct FTri
{
    FVector A, B, C, N;
    int32 Component;
};

/** A component's LOD0 triangles in world space, each with its outward normal. */
void TrianglesOf(UStaticMeshComponent& Mesh, int32 Index, TArray<FTri>& Out)
{
    const UStaticMesh* Static = Mesh.GetStaticMesh();
    const FStaticMeshRenderData* Render = Static ? Static->GetRenderData() : nullptr;
    if (!Render || Render->LODResources.Num() == 0)
    {
        return;
    }
    const FStaticMeshLODResources& Lod = Render->LODResources[0];
    const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
    const FTransform& ToWorld = Mesh.GetComponentTransform();
    const FMatrix NormalMatrix = ToWorld.ToMatrixWithScale().Inverse().GetTransposed();
    for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
    {
        const uint32 V[3] = {Indices[I], Indices[I + 1], Indices[I + 2]};
        FTri T;
        T.A = ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(V[0])));
        T.B = ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(V[1])));
        T.C = ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(V[2])));
        T.N = FVector::CrossProduct(T.B - T.A, T.C - T.A).GetSafeNormal();
        if (T.N.IsNearlyZero())
        {
            continue;
        }
        // the winding's normal turned to the side the mesh's own vertex normals face
        FVector Shading = FVector::ZeroVector;
        for (const uint32 Each : V)
        {
            Shading += NormalMatrix.TransformVector(FVector(FVector4(Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Each))));
        }
        T.N = FVector::DotProduct(T.N, Shading) < 0.0 ? -T.N : T.N;
        T.Component = Index;
        Out.Add(T);
    }
}

struct FCutter
{
    const UWorld& World;
    const FPrecip& Precip;
    const FSampling& Sampling;
    const TArray<FVector>& Dirs;
    double SkyZ;
    double SiteCm;
    FThreadSafeCounter& Budget; // sites still allowed to refine
    FThreadSafeCounter& Traces;

    void Sample(const FVector& P, const FVector& N, double& E, double& C) const
    {
        ExposureAt(World, P, N, Dirs, SkyZ, Sampling.Channel, {}, E, C);
        Traces.Add(Dirs.Num());
    }

    void Cut(const FVector& A, const FVector& B, const FVector& C, const FTri& T, TArray<FSite>& Out) const
    {
        const double Longest = FMath::Sqrt(FMath::Max3(FVector::DistSquared(A, B), FVector::DistSquared(B, C), FVector::DistSquared(C, A)));
        const FVector AB = 0.5 * (A + B), BC = 0.5 * (B + C), CA = 0.5 * (C + A);
        auto Split = [&]() {
            Cut(A, AB, CA, T, Out);
            Cut(AB, B, BC, T, Out);
            Cut(CA, BC, C, T, Out);
            Cut(AB, BC, CA, T, Out);
        };
        // a piece no fall direction reaches (it faces away from the whole cone) catches nothing: one site, uncut
        bool bFaces = false;
        for (const FVector& Dir : Dirs)
        {
            bFaces |= FVector::DotProduct(T.N, Dir) > 0.0;
        }
        if (Longest > SiteCm && bFaces)
        {
            Split();
            return;
        }
        FSite Site;
        Site.Pos = (A + B + C) / 3.0;
        Site.Normal = T.N;
        Site.Area = 0.5 * FVector::CrossProduct(B - A, C - A).Size();
        Site.Component = T.Component;
        if (bFaces)
        {
            // the middle counts half, each corner a sixth: exact for exposure varying linearly over the piece
            double E[4], K[4];
            Sample(Site.Pos, T.N, E[0], K[0]);
            Sample(A, T.N, E[1], K[1]);
            Sample(B, T.N, E[2], K[2]);
            Sample(C, T.N, E[3], K[3]);
            const double Spread = FMath::Max(FMath::Max(E[0], E[1]), FMath::Max(E[2], E[3])) - FMath::Min(FMath::Min(E[0], E[1]), FMath::Min(E[2], E[3]));
            if (Spread > Sampling.Refine && 0.5 * Longest >= Sampling.MinSiteCm && Budget.Decrement() >= 0)
            {
                Split();
                return;
            }
            Site.Exposure = 0.5 * E[0] + (E[1] + E[2] + E[3]) / 6.0;
            Site.Catch = 0.5 * K[0] + (K[1] + K[2] + K[3]) / 6.0;
        }
        Out.Add(Site);
    }
};
} // namespace

bool BuildSites(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, FField& Field, FString& Why)
{
    TArray<FTri> Tris;
    double Area = 0.0;
    FBox Bounds(ForceInit);
    for (int32 I = 0; I < Field.Components.Num(); ++I)
    {
        const int32 Before = Tris.Num();
        TrianglesOf(*Field.Components[I], I, Tris);
        for (int32 K = Before; K < Tris.Num(); ++K)
        {
            Area += 0.5 * FVector::CrossProduct(Tris[K].B - Tris[K].A, Tris[K].C - Tris[K].A).Size();
            Bounds += Tris[K].A, Bounds += Tris[K].B, Bounds += Tris[K].C;
        }
    }
    if (Tris.Num() == 0)
    {
        Why = TEXT("none of the surfaces has a static mesh with render data to lay weather on");
        return false;
    }
    // the base site size, raised so the uncut sites take at most half the budget (the rest goes to refinement); a
    // triangle cut to side s gives pieces of about s^2 / 2.3
    Field.Spacing = FMath::Max(Sampling.SiteCm, FMath::Sqrt(2.3 * Area / FMath::Max(1, Sampling.MaxSites / 2)));
    Field.SkyZ = Bounds.Max.Z + SkyMarginCm;
    const TArray<FVector> Dirs = SkyDirections(Precip, Sampling.Rays);
    FThreadSafeCounter Budget(Sampling.MaxSites / 2), Traces(0);
    const FCutter Cutter{World, Precip, Sampling, Dirs, Field.SkyZ, Field.Spacing, Budget, Traces};
    TArray<TArray<FSite>> Per;
    Per.SetNum(Tris.Num());
    ParallelFor(Tris.Num(), [&](int32 I) { Cutter.Cut(Tris[I].A, Tris[I].B, Tris[I].C, Tris[I], Per[I]); });
    for (TArray<FSite>& Each : Per)
    {
        Field.Sites.Append(MoveTemp(Each));
    }
    Field.Traces = Traces.GetValue();
    return true;
}
} // namespace McpWeather
