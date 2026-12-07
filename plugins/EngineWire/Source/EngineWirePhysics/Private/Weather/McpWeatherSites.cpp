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

// A piece of the base cut: a triangle cut to the site size, or left whole when no fall direction reaches it.
struct FPiece
{
    FVector A, B, C;
    int32 Tri;
    bool bFaces;
};

struct FCutter
{
    const UWorld& World;
    const FPrecip& Precip;
    const FSampling& Sampling;
    const TArray<FVector>& Dirs;
    double SkyZ;
    double SiteCm;
    FThreadSafeCounter& Budget; // sites refinement may still add
    FThreadSafeCounter& Traces;

    void Sample(const FVector& P, const FVector& N, double& E, double& C) const
    {
        ExposureAt(World, P, N, Dirs, SkyZ, Sampling.Channel, {}, E, C);
        Traces.Add(Dirs.Num());
    }

    static double Longest(const FVector& A, const FVector& B, const FVector& C)
    {
        return FMath::Sqrt(FMath::Max3(FVector::DistSquared(A, B), FVector::DistSquared(B, C), FVector::DistSquared(C, A)));
    }

    // The base cut, to the site size. A piece no fall direction reaches (it faces away from the whole cone) catches
    // nothing: it stays one piece, uncut.
    void Base(const FVector& A, const FVector& B, const FVector& C, const FTri& T, int32 Tri, TArray<FPiece>& Out) const
    {
        bool bFaces = false;
        for (const FVector& Dir : Dirs)
        {
            bFaces |= FVector::DotProduct(T.N, Dir) > 0.0;
        }
        if (Longest(A, B, C) > SiteCm && bFaces)
        {
            const FVector AB = 0.5 * (A + B), BC = 0.5 * (B + C), CA = 0.5 * (C + A);
            Base(A, AB, CA, T, Tri, Out);
            Base(AB, B, BC, T, Tri, Out);
            Base(CA, BC, C, T, Tri, Out);
            Base(AB, BC, CA, T, Tri, Out);
            return;
        }
        Out.Add({A, B, C, Tri, bFaces});
    }

    // A base piece sampled, and cut again while the exposure its corners and middle see differs by more than Refine
    // and the budget holds the three sites each cut adds.
    void Refine(const FVector& A, const FVector& B, const FVector& C, const FTri& T, bool bFaces, TArray<FSite>& Out) const
    {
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
            if (Spread > Sampling.Refine && 0.5 * Longest(A, B, C) >= Sampling.MinSiteCm && Budget.Subtract(3) >= 3)
            {
                const FVector AB = 0.5 * (A + B), BC = 0.5 * (B + C), CA = 0.5 * (C + A);
                Refine(A, AB, CA, T, true, Out);
                Refine(AB, B, BC, T, true, Out);
                Refine(CA, BC, C, T, true, Out);
                Refine(AB, BC, CA, T, true, Out);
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
    // the base site size, raised so the uncut sites take about half the budget (the rest goes to refinement); a
    // triangle cut to side s gives pieces of about s^2 / 2.3
    Field.Spacing = FMath::Max(Sampling.SiteCm, FMath::Sqrt(2.3 * Area / FMath::Max(1, Sampling.MaxSites / 2)));
    Field.SkyZ = Bounds.Max.Z + SkyMarginCm;
    const TArray<FVector> Dirs = SkyDirections(Precip, Sampling.Rays);
    FThreadSafeCounter Budget(0), Traces(0);
    TArray<FPiece> Pieces;
    // The estimate is about the cut's area alone: while the pieces are more than maxSites the size is raised, until
    // each triangle is one piece. A mesh of more triangles the fall reaches than maxSites cannot be held to it.
    for (bool bFits = false; !bFits;)
    {
        const FCutter Cut{World, Precip, Sampling, Dirs, Field.SkyZ, Field.Spacing, Budget, Traces};
        Pieces.Reset();
        for (int32 I = 0; I < Tris.Num(); ++I)
        {
            Cut.Base(Tris[I].A, Tris[I].B, Tris[I].C, Tris[I], I, Pieces);
        }
        bFits = Pieces.Num() <= Sampling.MaxSites;
        if (!bFits && Pieces.Num() == Tris.Num())
        {
            Why = FString::Printf(TEXT("maxSites %d is fewer than the surfaces' %d triangles, each at least one launch site: raise maxSites"), Sampling.MaxSites, Tris.Num());
            return false;
        }
        Field.Spacing *= bFits ? 1.0 : 1.5;
    }
    const FCutter Cutter{World, Precip, Sampling, Dirs, Field.SkyZ, Field.Spacing, Budget, Traces};
    Budget.Set(Sampling.MaxSites - Pieces.Num());
    TArray<TArray<FSite>> Per;
    Per.SetNum(Pieces.Num());
    ParallelFor(Pieces.Num(), [&](int32 I) { Cutter.Refine(Pieces[I].A, Pieces[I].B, Pieces[I].C, Tris[Pieces[I].Tri], Pieces[I].bFaces, Per[I]); });
    for (TArray<FSite>& Each : Per)
    {
        Field.Sites.Append(MoveTemp(Each));
    }
    Field.Traces = Traces.GetValue();
    return true;
}
} // namespace McpWeather
