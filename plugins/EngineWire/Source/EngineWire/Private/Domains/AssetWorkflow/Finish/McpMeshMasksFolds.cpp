// McpMeshMasksFolds.cpp: see the header.
#include "Domains/AssetWorkflow/Finish/McpMeshMasksFolds.h"

#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

namespace McpMeshMasks::MaskParts
{
namespace
{
// Between the two triangles of an edge, in radians: above 0 where it is a rim, the far corner of the second behind the first, and below 0
// where it is a crease; none at an open border and beside a triangle without area, which has no normal.
double FoldAngle(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeId)
{
    const UE::Geometry::FIndex2i Triangles = Mesh.GetEdgeT(EdgeId);
    const FVector3d A = Mesh.GetTriNormal(Triangles.A), B = Triangles.B < 0 ? FVector3d::ZeroVector : Mesh.GetTriNormal(Triangles.B);
    if (A.SquaredLength() < 0.5 || B.SquaredLength() < 0.5)
    {
        return 0.0;
    }
    const double Angle = FMath::Acos(FMath::Clamp(A.Dot(B), -1.0, 1.0));
    return A.Dot(Mesh.GetVertex(Mesh.GetEdgeOpposingV(EdgeId).B) - Mesh.GetVertex(Mesh.GetEdgeV(EdgeId).A)) < 0.0 ? Angle : -Angle;
}

// Whether a face ends at the fold: at a rim that was not rounded, of 50 degrees (45 are a plain chamfer's), and at a crease of 35, where two
// parts meet, as a pupil and its eye.
bool IsSharp(double Fold)
{
    return Fold > 0.87 || Fold < -0.61;
}
} // namespace

void BakeFolds(const UE::Geometry::FDynamicMesh3& Mesh, TArray<float>& OutConvex, TArray<float>& OutConcave)
{
    OutConvex.Init(0.0f, Mesh.MaxVertexID());
    OutConcave.Init(0.0f, Mesh.MaxVertexID());
    for (const int32 EdgeId : Mesh.EdgeIndicesItr())
    {
        const float Fold = static_cast<float>(FoldAngle(Mesh, EdgeId));
        const UE::Geometry::FIndex2i Ends = Mesh.GetEdgeV(EdgeId);
        for (const int32 Vertex : {Ends.A, Ends.B})
        {
            OutConvex[Vertex] = FMath::Max(OutConvex[Vertex], Fold);
            OutConcave[Vertex] = FMath::Max(OutConcave[Vertex], -Fold);
        }
    }
}

FFaces SmoothFaces(const UE::Geometry::FDynamicMesh3& Mesh)
{
    FFaces Out;
    TArray<int32>& Face = Out.OfTriangle;
    const UE::Geometry::FDynamicMeshMaterialAttribute* const Slots = Mesh.HasAttributes() ? Mesh.Attributes()->GetMaterialID() : nullptr;
    TArray<int32> Open;
    Face.Init(INDEX_NONE, Mesh.MaxTriangleID());
    int32 Next = 0;
    for (const int32 First : Mesh.TriangleIndicesItr())
    {
        if (Face[First] != INDEX_NONE)
        {
            continue;
        }
        Face[First] = Next;
        Open.Add(First);
        while (Open.Num() > 0)
        {
            const int32 TriangleId = Open.Pop();
            const UE::Geometry::FIndex3i Sides = Mesh.GetTriEdges(TriangleId), Around = Mesh.GetTriNeighbourTris(TriangleId);
            for (int32 Side = 0; Side < 3; ++Side)
            {
                if (Around[Side] >= 0 && Face[Around[Side]] == INDEX_NONE && !IsSharp(FoldAngle(Mesh, Sides[Side])) && (!Slots || Slots->GetValue(Around[Side]) == Slots->GetValue(TriangleId)))
                {
                    Face[Around[Side]] = Next;
                    Open.Add(Around[Side]);
                }
            }
        }
        ++Next;
    }
    Out.OfCorner.Init(INDEX_NONE, Mesh.MaxTriangleID() * 3);
    for (const int32 Vertex : Mesh.VertexIndicesItr())
    {
        const int32 First = Out.Spots.Num();
        Mesh.EnumerateVertexTriangles(Vertex, [&](int32 TriangleId)
        {
            int32 Spot = First;
            while (Spot < Out.Spots.Num() && Out.Spots[Spot].Face != Face[TriangleId])
            {
                ++Spot;
            }
            if (Spot == Out.Spots.Num())
            {
                Out.Spots.Add({Vertex, Face[TriangleId]});
            }
            Out.OfCorner[TriangleId * 3 + Mesh.GetTriangle(TriangleId).IndexOf(Vertex)] = Spot;
        });
    }
    return Out;
}

void BakeBends(const UE::Geometry::FDynamicMesh3& Mesh, const FFaces& Faces, double Reach, double Scale, TArray<float>& OutRim, TArray<float>& OutCrease)
{
    struct FPiece // of a fold, no longer than Reach: found by the cube its middle is in
    {
        int32 Edge;
        float Begins, Ends; // along it, 0 to 1
    };
    const double Width = Reach * 2.0, Side = Width * 1.25;
    TArray<float> Angles; // by edge
    Angles.Init(0.0f, Mesh.MaxEdgeID());
    TMap<TPair<int32, FIntVector>, TArray<FPiece>> Cubes; // by smooth face
    const auto CubeOf = [Side](const FVector3d& Place)
    {
        return FIntVector(FMath::FloorToInt32(Place.X / Side), FMath::FloorToInt32(Place.Y / Side), FMath::FloorToInt32(Place.Z / Side));
    };
    for (const int32 Edge : Mesh.EdgeIndicesItr())
    {
        const double Fold = FoldAngle(Mesh, Edge);
        const UE::Geometry::FIndex2i Two = Mesh.GetEdgeV(Edge), Beside = Mesh.GetEdgeT(Edge);
        const FVector3d From = Mesh.GetVertex(Two.A), Along = Mesh.GetVertex(Two.B) - From;
        if (FMath::Abs(Fold) < 0.0044 || Along.SquaredLength() < 1.0e-12) // a quarter of a degree
        {
            continue;
        }
        Angles[Edge] = static_cast<float>(Fold);
        const int32 Pieces = static_cast<int32>(FMath::Clamp(FMath::CeilToDouble(Along.Length() / Reach), 1.0, 64.0)); // more only where maxTriangles stopped the split
        for (int32 Index = 0; Index < Pieces; ++Index)
        {
            const FPiece Piece{Edge, static_cast<float>(Index) / Pieces, static_cast<float>(Index + 1) / Pieces};
            const FIntVector Cube = CubeOf(From + Along * ((Index + 0.5) / Pieces));
            Cubes.FindOrAdd({Faces.OfTriangle[Beside.A], Cube}).Add(Piece);
            if (Faces.OfTriangle[Beside.B] != Faces.OfTriangle[Beside.A])
            {
                Cubes.FindOrAdd({Faces.OfTriangle[Beside.B], Cube}).Add(Piece);
            }
        }
    }
    // Every piece near a spot on its face: what lies behind a sharp fold is another face, whose folds are its own.
    const auto EachNear = [&](const FFaces::FSpot& Spot, const auto& Visit)
    {
        const FIntVector Middle = CubeOf(Mesh.GetVertex(Spot.Vertex));
        for (int32 Beside = 0; Beside < 27; ++Beside)
        {
            const TArray<FPiece>* const Here = Cubes.Find({Spot.Face, Middle + FIntVector(Beside % 3 - 1, Beside / 3 % 3 - 1, Beside / 9 - 1)});
            for (int32 At = 0; Here && At < Here->Num(); ++At)
            {
                Visit((*Here)[At]);
            }
        }
    };
    // The point of a piece nearest to a place, from there; OutAt is where on its fold that is.
    const auto NearestOn = [&Mesh](const FPiece& Piece, const FVector3d& Place, double& OutAt)
    {
        const UE::Geometry::FIndex2i Two = Mesh.GetEdgeV(Piece.Edge);
        const FVector3d From = Mesh.GetVertex(Two.A) - Place, Along = Mesh.GetVertex(Two.B) - Mesh.GetVertex(Two.A);
        OutAt = FMath::Clamp<double>(-From.Dot(Along) / Along.SquaredLength(), Piece.Begins, Piece.Ends);
        return FVector3d(From + Along * OutAt);
    };
    const auto ShareOf = [Scale](double Angle, double None, double All) { return static_cast<float>(FMath::Clamp((FMath::RadiansToDegrees(Angle * Scale) - None) / (All - None), 0.0, 1.0)); };
    TArray<float> Whole[2], Shares[2]; // of a rim and of a crease, by spot: a rounding's there, and what it comes to: first inside a rounding, then beside it
    for (TArray<float>* Each : {&Whole[0], &Whole[1], &Shares[0], &Shares[1]})
    {
        Each->Init(0.0f, Faces.Spots.Num());
    }
    ParallelFor(Faces.Spots.Num(), [&](int32 Spot)
    {
        struct FFacet
        {
            FVector3d Normal, Place;
        };
        const FVector3d Place = Mesh.GetVertex(Faces.Spots[Spot].Vertex);
        TArray<FVector3d, TInlineAllocator<8>> Seen; // the facets that meet there, each once however it is split
        FVector3d Own = FVector3d::ZeroVector;
        Mesh.EnumerateVertexTriangles(Faces.Spots[Spot].Vertex, [&](int32 TriangleId)
        {
            const FVector3d Normal = Mesh.GetTriNormal(TriangleId);
            if (Faces.OfTriangle[TriangleId] == Faces.Spots[Spot].Face && !Seen.ContainsByPredicate([&Normal](const FVector3d& Each) { return Each.Dot(Normal) > 0.9999; }))
            {
                Seen.Add(Normal);
                Own += Normal;
            }
        });
        Own = Own.GetSafeNormal();
        TArray<FFacet, TInlineAllocator<64>> Facets[2]; // at the soft folds of each kind; drawn back to Own the farther the fold is
        EachNear(Faces.Spots[Spot], [&](const FPiece& Piece)
        {
            double At = 0.0;
            const FVector3d Nearest = NearestOn(Piece, Place, At);
            const double Near = 1.0 - Nearest.SquaredLength() / (Width * Width);
            if (Near <= 0.0 || IsSharp(Angles[Piece.Edge]))
            {
                return;
            }
            const UE::Geometry::FIndex2i Two = Mesh.GetEdgeV(Piece.Edge), Both = Mesh.GetEdgeT(Piece.Edge);
            const FVector3d Along = (Mesh.GetVertex(Two.B) - Mesh.GetVertex(Two.A)).GetSafeNormal(1.0e-20);
            for (const int32 TriangleId : {Both.A, Both.B})
            {
                const FVector3d Into = Mesh.GetTriCentroid(TriangleId) - Mesh.GetVertex(Two.A);
                Facets[Angles[Piece.Edge] > 0.0f ? 0 : 1].Add({FMath::Lerp(Own, Mesh.GetTriNormal(TriangleId), FMath::Sqrt(Near)).GetSafeNormal(),
                                                             Nearest + (Into - Along * Into.Dot(Along)).GetSafeNormal(1.0e-20) * Reach * 0.05});
            }
        });
        // The widest turn between two of them: whatever turns most from any one is an end of it, and what turns most from there the other.
        for (int32 Kind = 0; Kind < 2; ++Kind)
        {
            const TArray<FFacet, TInlineAllocator<64>>& All = Facets[Kind];
            int32 At = 0, Before = 0;
            double Least = 1.0; // the cosine
            for (int32 Pass = 0; Pass < 3 && All.Num() > 0; ++Pass)
            {
                Before = At;
                Least = 1.0;
                for (int32 Index = 0; Index < All.Num(); ++Index)
                {
                    const double Cosine = All[Before].Normal.Dot(All[Index].Normal);
                    const double Apart = (All[Index].Normal - All[Before].Normal).Dot(All[Index].Place - All[Before].Place);
                    if (Cosine < Least && (Kind == 0 ? Apart : -Apart) > 0.0)
                    {
                        Least = Cosine;
                        At = Index;
                    }
                }
            }
            if (Least < 1.0)
            {
                const double One = FMath::Acos(FMath::Clamp(Own.Dot(All[Before].Normal), -1.0, 1.0)), Other = FMath::Acos(FMath::Clamp(Own.Dot(All[At].Normal), -1.0, 1.0));
                Whole[Kind][Spot] = ShareOf(FMath::Acos(FMath::Max(Least, -1.0)), 76.0, 86.0);
                Shares[Kind][Spot] = Whole[Kind][Spot] * static_cast<float>(FMath::Min(1.0, 6.0 * FMath::Min(One, Other) / (One + Other)));
            }
        }
    });
    ParallelFor(Faces.Spots.Num(), [&](int32 Spot)
    {
        EachNear(Faces.Spots[Spot], [&](const FPiece& Piece)
        {
            double At = 0.0;
            const double Distance = NearestOn(Piece, Mesh.GetVertex(Faces.Spots[Spot].Vertex), At).Length(), Angle = FMath::Abs(Angles[Piece.Edge]);
            const UE::Geometry::FIndex2i Two = Mesh.GetEdgeV(Piece.Edge), Both = Mesh.GetEdgeT(Piece.Edge);
            const int32 Kind = Angles[Piece.Edge] > 0.0f ? 0 : 1, TriangleId = Faces.OfTriangle[Both.A] == Faces.Spots[Spot].Face ? Both.A : Both.B;
            const auto WholeAt = [&](int32 Vertex) { return Whole[Kind][Faces.OfCorner[TriangleId * 3 + Mesh.GetTriangle(TriangleId).IndexOf(Vertex)]]; };
            const double There = IsSharp(Angles[Piece.Edge]) ? ShareOf(Angle, 35.0, 80.0) : FMath::Lerp<double>(WholeAt(Two.A), WholeAt(Two.B), At);
            Shares[Kind][Spot] = FMath::Max(Shares[Kind][Spot], static_cast<float>(There - Distance / Width));
        });
    });
    SpareThinParts(Mesh, Faces, Width, Shares[0]);
    OutRim.Init(0.0f, Mesh.MaxVertexID());
    OutCrease.Init(0.0f, Mesh.MaxVertexID());
    for (int32 Spot = 0; Spot < Faces.Spots.Num(); ++Spot)
    {
        // In an inner corner nothing is worn, and on a rim lies no dirt. A rim goes on past a crease that ends at it; but where the rim ends
        // at one, as a lamp's does on its panel, it would be worn onto what it stands on.
        const FFaces::FSpot Here = Faces.Spots[Spot];
        int32 Meet[2] = {0, 0};
        bool bSharp[2] = {false, false};
        for (const int32 Edge : Mesh.VtxEdgesItr(Here.Vertex))
        {
            const UE::Geometry::FIndex2i Beside = Mesh.GetEdgeT(Edge);
            const int32 Kind = Angles[Edge] > 0.0f ? 0 : 1;
            if (FMath::Abs(Angles[Edge]) > 0.1f && (Faces.OfTriangle[Beside.A] == Here.Face || Faces.OfTriangle[Beside.B] == Here.Face))
            {
                ++Meet[Kind];
                bSharp[Kind] |= IsSharp(Angles[Edge]);
            }
        }
        OutRim[Here.Vertex] = FMath::Max(OutRim[Here.Vertex], bSharp[1] && Meet[0] < 2 ? 0.0f : Shares[0][Spot]);
        OutCrease[Here.Vertex] = FMath::Max(OutCrease[Here.Vertex], bSharp[0] && Meet[1] < 2 ? 0.0f : Shares[1][Spot]);
    }
}
} // namespace McpMeshMasks::MaskParts
