// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Spatial/McpPlanarRegions.h"

namespace McpPlanar
{
namespace
{
constexpr int32 OverlapDirectPairs = 1024; // below this many triangle pairs every pair is clipped; above, a grid finds them

using FPolygon = TArray<FVector2D, TInlineAllocator<9>>; // a triangle clipped by three edges has at most six corners

double SignedArea(const FVector2D* Corners, int32 Num)
{
    double Twice = 0.0;
    for (int32 Index = 0; Index < Num; ++Index)
    {
        const FVector2D& P = Corners[Index];
        const FVector2D& Q = Corners[(Index + 1) % Num];
        Twice += P.X * Q.Y - Q.X * P.Y;
    }
    return 0.5 * Twice;
}

// Keeps the part of Polygon on the left of the edge From -> To.
void ClipByEdge(const FVector2D& From, const FVector2D& To, FPolygon& Polygon)
{
    FPolygon Kept;
    const FVector2D Edge = To - From;
    auto Side = [&From, &Edge](const FVector2D& P) { return FVector2D::CrossProduct(Edge, P - From); };
    for (int32 Index = 0; Index < Polygon.Num(); ++Index)
    {
        const FVector2D& P = Polygon[Index];
        const FVector2D& Q = Polygon[(Index + 1) % Polygon.Num()];
        const double SP = Side(P);
        const double SQ = Side(Q);
        if (SP >= 0.0)
        {
            Kept.Add(P);
        }
        if ((SP >= 0.0) != (SQ >= 0.0))
        {
            Kept.Add(P + (Q - P) * (SP / (SP - SQ)));
        }
    }
    Polygon = MoveTemp(Kept);
}

FBox2D TriangleBox(const FVector2D* T)
{
    FBox2D Box(ForceInit);
    Box += T[0];
    Box += T[1];
    Box += T[2];
    return Box;
}
} // namespace

double TriangleOverlap(const FVector2D* A, const FVector2D* B, FBox2D& Box)
{
    // Both counter-clockwise, so "inside" is left of each of A's edges.
    FVector2D Clip[3] = {A[0], A[1], A[2]};
    if (SignedArea(Clip, 3) < 0.0)
    {
        Swap(Clip[1], Clip[2]);
    }
    FPolygon Polygon = {B[0], B[1], B[2]};
    for (int32 Edge = 0; Edge < 3 && Polygon.Num() >= 3; ++Edge)
    {
        ClipByEdge(Clip[Edge], Clip[(Edge + 1) % 3], Polygon);
    }
    if (Polygon.Num() < 3)
    {
        return 0.0;
    }
    const double Area = FMath::Abs(SignedArea(Polygon.GetData(), Polygon.Num()));
    if (Area > 0.0)
    {
        for (const FVector2D& Corner : Polygon)
        {
            Box += Corner;
        }
    }
    return Area;
}

FOverlap Overlap(const TArray<FVector2D>& A, const TArray<FVector2D>& B)
{
    FOverlap Out;
    const int32 NumA = A.Num() / 3;
    const int32 NumB = B.Num() / 3;
    if (NumA == 0 || NumB == 0)
    {
        return Out;
    }
    TArray<FBox2D> BoxA, BoxB;
    FBox2D AllA(ForceInit), AllB(ForceInit);
    for (int32 T = 0; T < NumA; ++T)
    {
        AllA += BoxA.Add_GetRef(TriangleBox(&A[T * 3]));
    }
    for (int32 T = 0; T < NumB; ++T)
    {
        AllB += BoxB.Add_GetRef(TriangleBox(&B[T * 3]));
    }
    if (!AllA.Intersect(AllB))
    {
        return Out;
    }
    if (int64(NumA) * NumB <= OverlapDirectPairs)
    {
        for (int32 TA = 0; TA < NumA; ++TA)
        {
            for (int32 TB = 0; TB < NumB; ++TB)
            {
                if (BoxA[TA].Intersect(BoxB[TB]))
                {
                    Out.Area += TriangleOverlap(&A[TA * 3], &B[TB * 3], Out.Box);
                }
            }
        }
        return Out;
    }
    // A grid over the shared bounds, about one of B's triangles per cell: each of A's triangles is clipped against the
    // triangles of B in the cells it covers, each pair once.
    const FBox2D Shared(FVector2D::Max(AllA.Min, AllB.Min), FVector2D::Min(AllA.Max, AllB.Max));
    const int32 Side = FMath::Clamp(FMath::CeilToInt(FMath::Sqrt(double(NumB))), 1, 256);
    const FVector2D Cell = FVector2D::Max((Shared.Max - Shared.Min) / Side, FVector2D(1e-6, 1e-6));
    auto CellOf = [&Shared, &Cell, Side](const FVector2D& P)
    {
        return FIntPoint(FMath::Clamp(FMath::FloorToInt((P.X - Shared.Min.X) / Cell.X), 0, Side - 1),
                         FMath::Clamp(FMath::FloorToInt((P.Y - Shared.Min.Y) / Cell.Y), 0, Side - 1));
    };
    TArray<TArray<int32>> Grid;
    Grid.SetNum(Side * Side);
    for (int32 TB = 0; TB < NumB; ++TB)
    {
        if (!BoxB[TB].Intersect(Shared))
        {
            continue;
        }
        const FIntPoint Lo = CellOf(BoxB[TB].Min), Hi = CellOf(BoxB[TB].Max);
        for (int32 X = Lo.X; X <= Hi.X; ++X)
        {
            for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
            {
                Grid[Y * Side + X].Add(TB);
            }
        }
    }
    TArray<int32> Stamp;
    Stamp.Init(INDEX_NONE, NumB);
    for (int32 TA = 0; TA < NumA; ++TA)
    {
        if (!BoxA[TA].Intersect(Shared))
        {
            continue;
        }
        const FIntPoint Lo = CellOf(BoxA[TA].Min), Hi = CellOf(BoxA[TA].Max);
        for (int32 X = Lo.X; X <= Hi.X; ++X)
        {
            for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
            {
                for (const int32 TB : Grid[Y * Side + X])
                {
                    if (Stamp[TB] != TA && BoxA[TA].Intersect(BoxB[TB]))
                    {
                        Stamp[TB] = TA;
                        Out.Area += TriangleOverlap(&A[TA * 3], &B[TB * 3], Out.Box);
                    }
                }
            }
        }
    }
    return Out;
}
} // namespace McpPlanar
