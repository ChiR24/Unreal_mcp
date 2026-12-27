// McpMeshMasks.cpp: see the header. The masks are measured on the mesh alone, vertex by vertex, and repeat exactly.
#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"
#include "Domains/AssetWorkflow/Finish/McpMeshMasksFolds.h"

#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

namespace McpMeshMasks
{
namespace MaskParts
{
constexpr int32 MinRays = 8;
constexpr int32 MaxRays = 256;
constexpr int32 MaxBlur = 16;
// Vertices times rays one bake may trace; past that the rays are cut (never below the minimum) to keep the call short.
constexpr int64 MaxRayTests = 16000000;

// Vertex normals, each face weighted by the angle it takes at the vertex, indexed by vertex id; a vertex no triangle uses stays
// zero. By area, the way a seam's vertices look jumped with the size of the triangles that happen to meet there, and its dirt
// ran out in streaks.
void BakeVertexNormals(const UE::Geometry::FDynamicMesh3& Mesh, TArray<FVector3d>& OutNormals)
{
    OutNormals.Init(FVector3d(0.0, 0.0, 0.0), Mesh.MaxVertexID());
    for (const int32 TriangleId : Mesh.TriangleIndicesItr())
    {
        const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleId);
        const FVector3d Normal = Mesh.GetTriNormal(TriangleId), Angles = Mesh.GetTriInternalAnglesR(TriangleId);
        for (int32 Corner = 0; Corner < 3; ++Corner)
        {
            OutNormals[Triangle[Corner]] += Normal * Angles[Corner];
        }
    }
    for (const int32 VertexId : Mesh.VertexIndicesItr())
    {
        OutNormals[VertexId] = OutNormals[VertexId].GetSafeNormal(1.0e-20);
    }
}

// Open-ness at every vertex: the share of Rays cosine-weighted hemisphere rays, started just off the surface and
// no longer than Distance, that hit nothing, or, where it fades, less than nothing the nearer they do. The ray directions are a
// fixed spiral, so a bake repeats exactly.
void BakeAmbientOcclusion(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<FVector3d>& Normals, int32 Rays, double Distance, bool bFades,
                                 TArray<float>& OutOpenness)
{
    OutOpenness.Init(1.0f, Mesh.MaxVertexID());
    TArray<FVector3d> Directions;
    Directions.Reserve(Rays);
    const double GoldenAngle = DOUBLE_PI * (3.0 - FMath::Sqrt(5.0));
    for (int32 Index = 0; Index < Rays; ++Index)
    {
        const double U = (Index + 0.5) / Rays;
        Directions.Add(FVector3d(FMath::Sqrt(U) * FMath::Cos(Index * GoldenAngle), FMath::Sqrt(U) * FMath::Sin(Index * GoldenAngle), FMath::Sqrt(1.0 - U)));
    }
    TArray<int32> VertexIds;
    VertexIds.Reserve(Mesh.VertexCount());
    for (const int32 VertexId : Mesh.VertexIndicesItr())
    {
        VertexIds.Add(VertexId);
    }
    UE::Geometry::FDynamicMeshAABBTree3 Tree(&Mesh);
    const double Bias = FMath::Max(Distance * 1.0e-3, 1.0e-3);
    ParallelFor(VertexIds.Num(), [&](int32 Index)
    {
        const int32 VertexId = VertexIds[Index];
        const FVector3d Normal = Normals[VertexId];
        if (Normal.SquaredLength() < 0.5)
        {
            return; // a vertex no triangle uses has no side to look from
        }
        FVector3d AxisX;
        FVector3d AxisY;
        Normal.FindBestAxisVectors(AxisX, AxisY);
        const FVector3d Origin = Mesh.GetVertex(VertexId) + Normal * Bias;
        UE::Geometry::FDynamicMeshAABBTree3::FQueryOptions Options;
        Options.MaxDistance = Distance;
        double Blocked = 0.0;
        for (const FVector3d& Local : Directions)
        {
            const FRay3d Ray(Origin, AxisX * Local.X + AxisY * Local.Y + Normal * Local.Z);
            double Hit = 0.0;
            int32 Triangle = INDEX_NONE;
            if (bFades ? Tree.FindNearestHitTriangle(Ray, Hit, Triangle, Options) : Tree.TestAnyHitTriangle(Ray, Options))
            {
                Blocked += bFades ? FMath::Sqrt(FMath::Max(0.0, 1.0 - Hit / Distance)) : 1.0;
            }
        }
        OutOpenness[VertexId] = static_cast<float>(1.0 - Blocked / Rays);
    });
}

// The share of the surface in triangles longer than Distance: such a triangle takes its masks from its three corners
// alone, so a large flat face reads as dark, or as edged, as the places it meets its neighbours.
double BakeCoarseShare(const UE::Geometry::FDynamicMesh3& Mesh, double Distance)
{
    double Area = 0.0;
    double Coarse = 0.0;
    for (const int32 TriangleId : Mesh.TriangleIndicesItr())
    {
        FVector3d A, B, C;
        Mesh.GetTriVertices(TriangleId, A, B, C);
        const double TriangleArea = Mesh.GetTriArea(TriangleId);
        Area += TriangleArea;
        Coarse += FMath::Max3((B - A).SquaredLength(), (C - B).SquaredLength(), (A - C).SquaredLength()) > Distance * Distance ? TriangleArea : 0.0;
    }
    return Area > 0.0 ? Coarse / Area : 0.0;
}

// Averages every vertex with its one-ring neighbours, Iterations times, over the three masks stored as a vector.
void BakeBlurMasks(const UE::Geometry::FDynamicMesh3& Mesh, int32 Iterations, TArray<FVector3f>& InOutMasks)
{
    TArray<FVector3f> Next = InOutMasks;
    for (int32 Pass = 0; Pass < Iterations; ++Pass)
    {
        for (const int32 VertexId : Mesh.VertexIndicesItr())
        {
            FVector3f Sum = InOutMasks[VertexId];
            int32 Count = 1;
            for (const int32 Neighbour : Mesh.VtxVerticesItr(VertexId))
            {
                Sum += InOutMasks[Neighbour];
                ++Count;
            }
            Next[VertexId] = Sum / static_cast<float>(Count);
        }
        Swap(InOutMasks, Next);
    }
}
} // namespace MaskParts

FBaked Bake(const UE::Geometry::FDynamicMesh3& Mesh, const FSettings& Settings)
{
    using namespace MaskParts;
    FBaked Out;
    const UE::Geometry::FAxisAlignedBox3d Bounds = Mesh.GetBounds();
    const int32 Vertices = FMath::Max(1, Mesh.VertexCount());
    Out.Distance = Settings.Distance > 0.0 ? Settings.Distance : (Bounds.Max - Bounds.Min).Length() * 0.15;
    Out.Rays = static_cast<int32>(FMath::Clamp<int64>(MaxRayTests / Vertices, MinRays, FMath::Clamp(Settings.Rays, MinRays, MaxRays)));
    Out.CoarseShare = BakeCoarseShare(Mesh, Out.Distance);

    TArray<FVector3d> Normals;
    TArray<float> Openness;
    BakeVertexNormals(Mesh, Normals);
    BakeAmbientOcclusion(Mesh, Normals, Out.Rays, Out.Distance, Settings.bFades, Openness);
    TArray<float> Rim, Crease;
    const double Scale = FMath::Max(0.0, Settings.CurvatureScale);
    if (Settings.Reach <= 0.0)
    {
        BakeFolds(Mesh, Rim, Crease);
        for (TArray<float>* Folds : {&Rim, &Crease})
        {
            for (float& Each : *Folds)
            {
                Each = static_cast<float>(FMath::Clamp(Each * Scale * 2.0 / DOUBLE_PI, 0.0, 1.0));
            }
        }
    }
    else
    {
        BakeBends(Mesh, SmoothFaces(Mesh), Settings.Reach, Scale, Rim, Crease);
    }
    TArray<FVector3f> Masks;
    Masks.Init(FVector3f(1.0f, 1.0f, 1.0f), Mesh.MaxVertexID());
    for (const int32 VertexId : Mesh.VertexIndicesItr())
    {
        Masks[VertexId] = FVector3f(Openness[VertexId], 1.0f - Rim[VertexId], 1.0f - Crease[VertexId]);
    }
    BakeBlurMasks(Mesh, FMath::Clamp(Settings.Blur, 0, MaxBlur), Masks);

    const double Bottom = Bounds.Min.Z;
    const double Span = Bounds.Max.Z - Bounds.Min.Z;
    Out.Colors.Init(FVector4f(1.0f, 1.0f, 1.0f, 1.0f), Mesh.MaxVertexID());
    for (const int32 VertexId : Mesh.VertexIndicesItr())
    {
        const float Height = Span > 1.0e-6 ? static_cast<float>(FMath::Clamp((Mesh.GetVertex(VertexId).Z - Bottom) / Span, 0.0, 1.0)) : 0.0f;
        Out.Colors[VertexId] = FVector4f(Masks[VertexId].X, Masks[VertexId].Y, Masks[VertexId].Z, Height);
        Out.Mean += Out.Colors[VertexId];
    }
    Out.Mean /= static_cast<float>(Vertices);
    return Out;
}

void Put(UE::Geometry::FDynamicMesh3& Mesh, const TArray<FVector4f>& Colors)
{
    Mesh.EnableAttributes();
    if (!Mesh.Attributes()->HasPrimaryColors())
    {
        Mesh.Attributes()->EnablePrimaryColors();
    }
    UE::Geometry::FDynamicMeshColorOverlay* Overlay = Mesh.Attributes()->PrimaryColors();
    Overlay->ClearElements();
    TArray<int32> ElementIds;
    ElementIds.Init(INDEX_NONE, Mesh.MaxVertexID());
    for (const int32 VertexId : Mesh.VertexIndicesItr())
    {
        ElementIds[VertexId] = Overlay->AppendElement(Colors[VertexId]);
    }
    for (const int32 TriangleId : Mesh.TriangleIndicesItr())
    {
        const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleId);
        Overlay->SetTriangle(TriangleId, UE::Geometry::FIndex3i(ElementIds[Triangle.A], ElementIds[Triangle.B], ElementIds[Triangle.C]));
    }
}

int32 SplitLong(UE::Geometry::FDynamicMesh3& Mesh, double Longest, int32 MaxTriangles)
{
    struct FLong
    {
        double Length2 = 0.0;
        int32 Edge = INDEX_NONE;
        UE::Geometry::FIndex2i Ends;
    };
    if (!(Longest > 0.0))
    {
        return 0;
    }
    const auto Longer = [](const FLong& A, const FLong& B) { return A.Length2 > B.Length2; };
    TArray<FLong> Waiting; // a heap, the longest first: it is then the longest of both its triangles, whose angles stay sound
    const auto Consider = [&](int32 Edge)
    {
        const UE::Geometry::FIndex2i Ends = Mesh.GetEdgeV(Edge);
        const double Length2 = (Mesh.GetVertex(Ends.A) - Mesh.GetVertex(Ends.B)).SquaredLength();
        if (Length2 > Longest * Longest)
        {
            Waiting.HeapPush(FLong{Length2, Edge, Ends}, Longer);
        }
    };
    for (const int32 Edge : Mesh.EdgeIndicesItr())
    {
        Consider(Edge);
    }
    int32 Splits = 0;
    while (Waiting.Num() > 0 && Mesh.TriangleCount() < MaxTriangles)
    {
        FLong Next;
        Waiting.HeapPop(Next, Longer);
        UE::Geometry::FDynamicMesh3::FEdgeSplitInfo Info;
        // A split leaves the edge's number to one of its halves.
        if (!Mesh.IsEdge(Next.Edge) || Mesh.GetEdgeV(Next.Edge) != Next.Ends || Mesh.SplitEdge(Next.Edge, Info) != UE::Geometry::EMeshResult::Ok)
        {
            continue;
        }
        ++Splits;
        for (const int32 Edge : Mesh.VtxEdgesItr(Info.NewVertex))
        {
            Consider(Edge);
        }
    }
    return Splits;
}
} // namespace McpMeshMasks
