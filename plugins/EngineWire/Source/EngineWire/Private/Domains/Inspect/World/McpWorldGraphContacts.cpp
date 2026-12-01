// Copyright (c) 2025 EngineWire Contributors
//
// What rests on what and what holds what in the world graph (McpWorldGraph.h), read from the filed boxes: a box rests
// on another when its bottom meets that one's top within ContactCm and their footprints overlap; it is inside another
// whose box holds it whole.

#include "Domains/Inspect/World/McpWorldGraph.h"

namespace McpWorldGraph
{
namespace
{
constexpr double ContactCm = 5.0;

double FootprintOverlap(const FBox& A, const FBox& B)
{
    const double X = FMath::Min(A.Max.X, B.Max.X) - FMath::Max(A.Min.X, B.Min.X);
    const double Y = FMath::Min(A.Max.Y, B.Max.Y) - FMath::Max(A.Min.Y, B.Min.Y);
    return X > 0.0 && Y > 0.0 ? X * Y : 0.0;
}
}

void FGraph::Contacts(int32 Index, TArray<int32>& OutOnTop, int32& OutSupport, TArray<int32>& OutInside) const
{
    OutSupport = INDEX_NONE;
    const FBox& Box = Objects[Index].Box;
    double SupportTop = -TNumericLimits<double>::Max();
    for (const int32 Other : Within(Box.ExpandBy(ContactCm), [](const FObject&) { return true; }))
    {
        if (Other == Index)
        {
            continue;
        }
        const FBox& O = Objects[Other].Box;
        const double Overlap = FootprintOverlap(Box, O);
        if (Overlap > 0.0 && FMath::Abs(O.Min.Z - Box.Max.Z) <= ContactCm && O.GetCenter().Z > Box.GetCenter().Z)
        {
            OutOnTop.Add(Other);
        }
        // Of the boxes whose tops meet this one's bottom, the highest holds it up (a rug on a floor: the rug).
        if (Overlap > 0.0 && FMath::Abs(Box.Min.Z - O.Max.Z) <= ContactCm && O.GetCenter().Z < Box.GetCenter().Z && O.Max.Z > SupportTop)
        {
            SupportTop = O.Max.Z;
            OutSupport = Other;
        }
        if (Box.IsInside(O) && O.GetVolume() < Box.GetVolume())
        {
            OutInside.Add(Other);
        }
    }
}
}
