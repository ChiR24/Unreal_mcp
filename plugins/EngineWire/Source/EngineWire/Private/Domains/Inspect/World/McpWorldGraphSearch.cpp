// Copyright (c) 2025 EngineWire Contributors
//
// The searches of the object layer (McpWorldGraph.h): the filed objects whose box meets a box, walking the cells it
// spans or, for a box wider than the filed cells, the cells there are; and the objects nearest a point.

#include "Domains/Inspect/World/McpWorldGraph.h"

#include "Domains/ControlActor/List/McpActorBox.h"

namespace McpWorldGraph
{
TArray<int32> FGraph::Within(const FBox& Box, TFunctionRef<bool(const FObject&)> Keep) const
{
    TArray<int32> Out;
    TSet<int32> Visited;
    auto Consider = [&](int32 Index)
    {
        bool bAlready = false;
        Visited.Add(Index, &bAlready);
        if (!bAlready && Objects[Index].Box.Intersect(Box) && Keep(Objects[Index]))
        {
            Out.Add(Index);
        }
    };
    FIntVector Min, Max;
    const bool bSmall = CellRange(Box, Min, Max);
    if (!bSmall && Cells.Num() < int64(Max.X - Min.X + 1) * (Max.Y - Min.Y + 1) * (Max.Z - Min.Z + 1))
    {
        // A box wider than the filed cells: walk the cells there are instead of the cells it spans.
        for (const TPair<FIntVector, TArray<int32>>& Cell : Cells)
        {
            for (const int32 Index : Cell.Value)
            {
                Consider(Index);
            }
        }
    }
    else
    {
        for (int32 X = Min.X; X <= Max.X; ++X)
            for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
                for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
                {
                    if (const TArray<int32>* Bucket = Cells.Find(FIntVector(X, Y, Z)))
                    {
                        for (const int32 Index : *Bucket)
                        {
                            Consider(Index);
                        }
                    }
                }
    }
    for (const int32 Index : Large)
    {
        Consider(Index);
    }
    return Out;
}

// OutFound: with a radius, every object within it, of which the Limit nearest are returned.
TArray<TPair<int32, double>> FGraph::Near(const FVector& Point, double Radius, int32 Limit, TFunctionRef<bool(const FObject&)> Keep,
                                         int32* OutFound) const
{
    // A fixed radius is one box query; without one, the search box doubles until Limit objects lie within its reach
    // (then nothing outside it can be nearer) or it covers every filed object.
    double Reach = Radius >= 0.0 ? Radius : CellCm;
    TArray<TPair<int32, double>> Found;
    for (;;)
    {
        Found.Reset();
        for (const int32 Index : Within(FBox(Point - FVector(Reach), Point + FVector(Reach)), Keep))
        {
            const double Distance = McpDistanceToBox(Objects[Index].Box, Point);
            if (Distance <= Reach)
            {
                Found.Emplace(Index, Distance);
            }
        }
        // mcp-cap: bound (the search widens until Limit objects lie within reach: the Limit nearest are asked for)
        if (Radius >= 0.0 || Found.Num() >= Limit || Reach > 4.0e7)
        {
            break;
        }
        Reach *= 2.0;
    }
    // Equally near objects: the smaller box first, so the thing at a spot comes before the floor under it.
    Found.Sort([this](const TPair<int32, double>& A, const TPair<int32, double>& B)
    {
        return A.Value != B.Value ? A.Value < B.Value : Objects[A.Key].Box.GetExtent().SizeSquared() < Objects[B.Key].Box.GetExtent().SizeSquared();
    });
    if (OutFound)
    {
        *OutFound = Found.Num();
    }
    if (Found.Num() > Limit)
    {
        // mcp-cap: reported (OutFound: query near with a radius answers matched and truncated)
        Found.SetNum(Limit);
    }
    return Found;
}
}
