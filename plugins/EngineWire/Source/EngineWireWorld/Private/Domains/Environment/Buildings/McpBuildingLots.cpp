// Copyright (c) 2025 EngineWire Contributors
//
// A city block split into lots (McpBuilding.h): each piece cut across its longer side until it is small enough, the
// lot subdivision of Parish and Mueller 2001 ("Procedural modeling of cities") on a rectangular block.

#include "Domains/Environment/Buildings/McpBuilding.h"

#include "Math/RandomStream.h"

namespace McpBuilding
{
namespace
{
void Split(const FLot& Lot, double MaxArea, double MinSide, FRandomStream& Random, TArray<FLot>& Out)
{
    const double Area = 4.0 * Lot.Half.X * Lot.Half.Y;
    const bool bAlongX = Lot.Half.X >= Lot.Half.Y;
    const double Long = 2.0 * (bAlongX ? Lot.Half.X : Lot.Half.Y);
    // A piece too small to halve into two lots MinSide long stays one lot, however large.
    if (Area <= MaxArea || Long < 2.0 * MinSide)
    {
        Out.Add(Lot);
        return;
    }
    const double Low = FMath::Max(0.35, MinSide / Long), High = FMath::Min(0.65, 1.0 - MinSide / Long);
    const double Cut = Low + (High - Low) * Random.FRand();
    const FVector2D Axis = bAlongX ? FVector2D(FMath::Cos(Lot.Yaw), FMath::Sin(Lot.Yaw)) : FVector2D(-FMath::Sin(Lot.Yaw), FMath::Cos(Lot.Yaw));
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const double Share = Side == 0 ? Cut : 1.0 - Cut;
        FLot Part = Lot;
        (bAlongX ? Part.Half.X : Part.Half.Y) = 0.5 * Long * Share;
        // The part's centre: from the piece's low end, along the axis, to the middle of its share.
        const double From = Side == 0 ? 0.0 : Cut * Long;
        Part.Centre = Lot.Centre + Axis * (-0.5 * Long + From + 0.5 * Long * Share);
        Split(Part, MaxArea, MinSide, Random, Out);
    }
}
} // namespace

TArray<FLot> SplitLots(const FLot& Block, double MaxArea, double MinSide, double Street, int32 Seed)
{
    FLot Inner = Block;
    Inner.Half = FVector2D(FMath::Max(0.0, Block.Half.X - Street), FMath::Max(0.0, Block.Half.Y - Street));
    TArray<FLot> Out;
    if (Inner.Half.X > 0.0 && Inner.Half.Y > 0.0)
    {
        FRandomStream Random(Seed);
        Split(Inner, FMath::Max(MaxArea, 1.0), FMath::Max(MinSide, 1.0), Random, Out);
    }
    return Out;
}
} // namespace McpBuilding
