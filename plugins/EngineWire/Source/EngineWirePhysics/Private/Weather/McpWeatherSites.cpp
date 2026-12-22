// Copyright (c) 2025 EngineWire Contributors
//
// Launch sites (McpWeather.h): each surface triangle cut to the site size, then cut again where the exposure points
// across it see differs (Fearing's importance-driven refinement), each piece one site carrying its exposure. The base
// cut is counted before any piece is made (a triangle cut to side s makes 4^depth pieces, however thin it is), and the
// site size raised until the count holds maxSites, so a thin road strip costs a count, not a cut thrown away. The sky
// test runs on the pieces while the game thread waits for it (its traces read the level's collision, which nothing may
// change meanwhile), within the request's deadline: refinement stops when the time runs out, and a piece the time left
// unsampled fails the analysis (WEATHER_TIMEOUT), since nothing can be laid there.

#include "Weather/McpWeather.h"

#include "Async/ParallelFor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/ThreadSafeCounter.h"
#include "HAL/ThreadSafeCounter64.h"
#include "McpPhysicsLatent.h"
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

/** A component's LOD0 triangle count, read from its index buffer: nothing is copied. */
int64 TriangleCount(const UStaticMeshComponent& Mesh)
{
    const UStaticMesh* Static = Mesh.GetStaticMesh();
    const FStaticMeshRenderData* Render = Static ? Static->GetRenderData() : nullptr;
    return Render && Render->LODResources.Num() > 0 ? Render->LODResources[0].IndexBuffer.GetNumIndices() / 3 : 0;
}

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
        if (T.N.IsNearlyZero() || T.A.ContainsNaN() || T.B.ContainsNaN() || T.C.ContainsNaN())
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
    const FSampling& Sampling;
    const TArray<FVector>& Dirs;
    const McpPhysicsLatent::FDeadline& Deadline;
    double SkyZ;
    const TArray<const AActor*>& Ignore; // the actors the sky test passes through
    FThreadSafeCounter& Budget;    // sites refinement may still add
    FThreadSafeCounter64& Traces;
    FThreadSafeCounter& SiteStops; // pieces refinement left whole for want of sites
    FThreadSafeCounter& TimeStops; // and for want of time

    void Sample(const FVector& P, const FVector& N, double& E, double& C) const
    {
        Traces.Add(ExposureAt(World, P, N, Dirs, SkyZ, Sampling.Channel, Ignore, E, C));
    }

    static double Longest(const FVector& A, const FVector& B, const FVector& C)
    {
        return FMath::Sqrt(FMath::Max3(FVector::DistSquared(A, B), FVector::DistSquared(B, C), FVector::DistSquared(C, A)));
    }

    // The base cut: Depth times into four, each side halved (BaseDepth says how many for the site size).
    static void Base(const FVector& A, const FVector& B, const FVector& C, int32 Depth, int32 Tri, bool bFaces, TArray<FPiece>& Out)
    {
        if (Depth > 0)
        {
            const FVector AB = 0.5 * (A + B), BC = 0.5 * (B + C), CA = 0.5 * (C + A);
            Base(A, AB, CA, Depth - 1, Tri, bFaces, Out);
            Base(AB, B, BC, Depth - 1, Tri, bFaces, Out);
            Base(CA, BC, C, Depth - 1, Tri, bFaces, Out);
            Base(AB, BC, CA, Depth - 1, Tri, bFaces, Out);
            return;
        }
        Out.Add({A, B, C, Tri, bFaces});
    }

    // A base piece sampled, and cut again while the exposure its middle and three points inside it see differs by more
    // than Refine, the time holds and the budget holds the three sites each cut adds.
    void Refine(const FVector& A, const FVector& B, const FVector& C, const FTri& T, bool bFaces, TArray<FSite>& Out) const
    {
        FSite Site;
        Site.Pos = (A + B + C) / 3.0;
        Site.Normal = T.N;
        Site.Area = 0.5 * FVector::CrossProduct(B - A, C - A).Size();
        Site.Component = T.Component;
        if (bFaces)
        {
            // the piece's exposure is the mean of three points inside it, each halfway from the middle to a corner
            // (exact for exposure varying quadratically over the piece); the middle joins them only to say whether the
            // exposure varies. Not the corners: a corner lies on the piece's edge, where the surface meets whatever
            // stands on it, so a piece under a wall standing on the floor's edge would be sampled in the wall's outer
            // face, where tilted particles graze past it, and read partly open though every point of it is covered.
            double E[4], K[4];
            Sample(Site.Pos, T.N, E[0], K[0]);
            Sample(0.5 * (A + Site.Pos), T.N, E[1], K[1]);
            Sample(0.5 * (B + Site.Pos), T.N, E[2], K[2]);
            Sample(0.5 * (C + Site.Pos), T.N, E[3], K[3]);
            const double Spread = FMath::Max(FMath::Max(E[0], E[1]), FMath::Max(E[2], E[3])) - FMath::Min(FMath::Min(E[0], E[1]), FMath::Min(E[2], E[3]));
            const bool bFiner = Spread > Sampling.Refine && 0.5 * Longest(A, B, C) >= Sampling.MinSiteCm;
            if (bFiner && Deadline.Passed())
            {
                TimeStops.Increment();
            }
            else if (bFiner && Budget.Subtract(3) >= 3)
            {
                const FVector AB = 0.5 * (A + B), BC = 0.5 * (B + C), CA = 0.5 * (C + A);
                Refine(A, AB, CA, T, true, Out);
                Refine(AB, B, BC, T, true, Out);
                Refine(CA, BC, C, T, true, Out);
                Refine(AB, BC, CA, T, true, Out);
                return;
            }
            else if (bFiner)
            {
                SiteStops.Increment();
            }
            Site.Exposure = (E[1] + E[2] + E[3]) / 3.0;
            Site.Catch = (K[1] + K[2] + K[3]) / 3.0;
        }
        Out.Add(Site);
    }
};
} // namespace

int32 BaseDepth(double Longest, double SiteCm)
{
    int32 Depth = 0;
    for (double Side = Longest; Side > SiteCm && Depth < MaxBaseDepth; Side *= 0.5)
    {
        ++Depth;
    }
    return Depth;
}

double BaseSpacing(const TArray<double>& Longest, const TArray<bool>& Faces, double Spacing, int32 MaxSites, int64& OutPieces)
{
    // the count stops as soon as it passes MaxSites; once the size is past every triangle's longest side each is one
    // piece, so the search ends wherever each triangle whole fits
    for (;;)
    {
        OutPieces = 0;
        for (int32 I = 0; I < Longest.Num() && OutPieces <= MaxSites; ++I)
        {
            OutPieces += Faces[I] ? int64(1) << (2 * BaseDepth(Longest[I], Spacing)) : int64(1);
        }
        // mcp-cap: bound   the spacing search stops once the pieces fit maxSites; a surface with more triangles than maxSites was refused before
        if (OutPieces <= MaxSites || Longest.Num() > MaxSites)
        {
            return Spacing;
        }
        Spacing *= 1.5;
    }
}

bool BuildSites(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const McpPhysicsLatent::FDeadline& Deadline, FField& Field,
                FString& Why, FString& Code)
{
    // each triangle is at least one site: counted from the index buffers before any triangle is read
    int64 Count = 0;
    for (const UStaticMeshComponent* Mesh : Field.Components)
    {
        Count += TriangleCount(*Mesh);
    }
    if (Count > Sampling.MaxSites)
    {
        Why = FString::Printf(TEXT("maxSites %d is fewer than the surfaces' %lld triangles, each at least one launch site: raise maxSites"), Sampling.MaxSites, Count);
        Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    // the sky domes are passed through as skyIgnore's actors are, and the sky plane lies above the laid surfaces but
    // those of the actors passed through, so it stays inside a dome even when the dome is laid too
    Field.SkyDomes = SkyDomes(World, Sampling.Channel, Field.SkyIgnore);
    Field.SkyIgnore.Append(Field.SkyDomes);
    TArray<FTri> Tris;
    double Area = 0.0;
    FBox Met(ForceInit), Passed(ForceInit); // the laid surfaces the sky test meets, and those it passes through
    for (int32 I = 0; I < Field.Components.Num(); ++I)
    {
        const int32 Before = Tris.Num();
        TrianglesOf(*Field.Components[I], I, Tris);
        FBox& Into = Field.SkyIgnore.Contains(Field.Components[I]->GetOwner()) ? Passed : Met;
        for (int32 K = Before; K < Tris.Num(); ++K)
        {
            Area += 0.5 * FVector::CrossProduct(Tris[K].B - Tris[K].A, Tris[K].C - Tris[K].A).Size();
            Into += Tris[K].A, Into += Tris[K].B, Into += Tris[K].C;
        }
    }
    if (Tris.Num() == 0)
    {
        Why = TEXT("none of the surfaces has a static mesh with render data to lay weather on"), Code = TEXT("NO_SURFACES");
        return false;
    }
    // over the laid surfaces the sky test meets and all other blocking geometry; over those it passes through (a sky dome
    // laid alone) only when nothing else is there
    Field.SkyZ = SkyTop(World, Sampling.Channel, Met.IsValid ? Met.Max.Z : -TNumericLimits<double>::Max(), Field.SkyIgnore, Field.SkyBy);
    Field.SkyZ = Met.IsValid || Field.SkyBy ? Field.SkyZ : Passed.Max.Z + SkyMarginCm;
    const TArray<FVector> Dirs = SkyDirections(Precip, Sampling.Rays);
    // a triangle no fall direction reaches (it faces away from the whole cone) catches nothing: it stays one piece
    TArray<double> Longest;
    TArray<bool> Faces;
    for (const FTri& T : Tris)
    {
        Longest.Add(FCutter::Longest(T.A, T.B, T.C));
        Faces.Add(Dirs.ContainsByPredicate([&T](const FVector& Dir) { return FVector::DotProduct(T.N, Dir) > 0.0; }));
    }
    // the base site size first estimated so the uncut sites take about half the budget (the rest goes to refinement;
    // a triangle cut to side s gives pieces of about s^2 / 2.3), then raised by half until the count holds maxSites
    int64 Pieces = 0;
    Field.Spacing = BaseSpacing(Longest, Faces, FMath::Max(Sampling.SiteCm, FMath::Sqrt(2.3 * Area / FMath::Max(1, Sampling.MaxSites / 2))), Sampling.MaxSites, Pieces);
    TArray<FPiece> Cut;
    Cut.Reserve(static_cast<int32>(Pieces));
    for (int32 I = 0; I < Tris.Num(); ++I)
    {
        FCutter::Base(Tris[I].A, Tris[I].B, Tris[I].C, Faces[I] ? BaseDepth(Longest[I], Field.Spacing) : 0, I, Faces[I], Cut);
    }
    FThreadSafeCounter Budget(Sampling.MaxSites - Cut.Num()), SiteStops(0), TimeStops(0), Unsampled(0);
    FThreadSafeCounter64 Traces(0);
    const FCutter Cutter{World, Sampling, Dirs, Deadline, Field.SkyZ, Field.SkyIgnore, Budget, Traces, SiteStops, TimeStops};
    TArray<TArray<FSite>> Per;
    Per.SetNum(Cut.Num());
    ParallelFor(Cut.Num(), [&](int32 I) {
        if (Cut[I].bFaces && Deadline.Passed())
        {
            Unsampled.Increment();
            return;
        }
        Cutter.Refine(Cut[I].A, Cut[I].B, Cut[I].C, Tris[Cut[I].Tri], Cut[I].bFaces, Per[I]);
    });
    Field.Traces = Traces.GetValue();
    if (Unsampled.GetValue() > 0)
    {
        Why = FString::Printf(TEXT("budgetSeconds (%g s) ran out with the sky test through %d of the %d launch sites (%lld traces), so nothing was laid: raise budgetSeconds, or lower rays or maxSites, or lay fewer surfaces"),
                              Sampling.BudgetSeconds, Cut.Num() - Unsampled.GetValue(), Cut.Num(), Field.Traces);
        Code = TEXT("WEATHER_TIMEOUT");
        return false;
    }
    for (TArray<FSite>& Each : Per)
    {
        Field.Sites.Append(MoveTemp(Each));
    }
    Field.Refinement = TimeStops.GetValue() > 0 ? TEXT("budgetSeconds") : SiteStops.GetValue() > 0 ? TEXT("maxSites") : TEXT("complete");
    return true;
}
} // namespace McpWeather
