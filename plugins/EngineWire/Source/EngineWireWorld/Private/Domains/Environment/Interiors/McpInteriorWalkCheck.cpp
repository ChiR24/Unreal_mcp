// Copyright (c) 2025 EngineWire Contributors
//
// The walk checked on a solution, and the cut-sets it sends back (McpInteriorWalk.cpp has the grid and the model side).
// For a set R of blocks, Exits(R) are the blocks next to R that a person could stand on with no item there, and the
// door blocks outside R. Any walk from a door to item i either stays in R, so its last block is in R and meets i's
// zone, or first leaves R through a block of Exits(R), which it stands on; so
//   reach(i) -> stand(b) for some b in Exits(R)  or  zone(i) meets R
// holds in every layout that walks, for any R. R0, the blocks walked on the layout just laid, gives the cut that layout
// breaks. Cut on R0 alone, the next layout clears one exit and the walk stops a block further on, a layout per block
// of a corridor; so the same cut also goes back for R0 grown a walkway at a time over floor a person could stand on
// (R1, R2, ...): each says how the corridor must go on past the exits before it, and the walk needs far fewer layouts.

#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

namespace McpInterior
{
namespace
{
// Blocks a walkway's breadth further from Region over floor a person could stand on.
TArray<bool> Grown(const FWalk& Walk, const TArray<bool>& Region, const TArray<bool>& Could)
{
    TArray<bool> Out = Region;
    TArray<int32> Front;
    for (int32 Block = 0; Block < Region.Num(); ++Block)
    {
        if (Region[Block]) Front.Add(Block);
    }
    for (int32 Step = 0; Step < Walk.K && Front.Num() > 0; ++Step)
    {
        TArray<int32> Next;
        for (const int32 Block : Front)
        {
            const int32 X = Block % Walk.BX, Y = Block / Walk.BX;
            for (const FIntPoint& To : {FIntPoint(X + 1, Y), FIntPoint(X - 1, Y), FIntPoint(X, Y + 1), FIntPoint(X, Y - 1)})
            {
                const int32 Index = To.Y * Walk.BX + To.X;
                if (To.X < 0 || To.Y < 0 || To.X >= Walk.BX || To.Y >= Walk.BY || Out[Index] || !Could[Index]) continue;
                Out[Index] = true;
                Next.Add(Index);
            }
        }
        Front = MoveTemp(Next);
    }
    return Out;
}

// Exits(R) and R's floor as rectangles: each row of cells it covers, in runs, grown down while the run below is the same.
void CutOf(const FWalk& Walk, int32 W, int32 D, const TArray<bool>& Region, const TArray<bool>& Could, TArray<int32>& OutExits, TArray<FIntRect>& OutInside)
{
    TSet<int32> Exits;
    TArray<bool> Covered;
    Covered.Init(false, Walk.NX * Walk.NY);
    for (int32 Block = 0; Block < Region.Num(); ++Block)
    {
        if (!Region[Block])
        {
            if (Walk.Door[Block] && Could[Block]) Exits.Add(Block);
            continue;
        }
        Walk.ForCells(Block, [&](int32 Cell) { Covered[Cell] = true; });
        const int32 X = Block % Walk.BX, Y = Block / Walk.BX;
        for (const FIntPoint& To : {FIntPoint(X + 1, Y), FIntPoint(X - 1, Y), FIntPoint(X, Y + 1), FIntPoint(X, Y - 1)})
        {
            const int32 Index = To.Y * Walk.BX + To.X;
            if (To.X >= 0 && To.Y >= 0 && To.X < Walk.BX && To.Y < Walk.BY && !Region[Index] && Could[Index]) Exits.Add(Index);
        }
    }
    OutExits = Exits.Array();
    OutExits.Sort();
    OutInside.Reset();
    TMap<FIntPoint, int32> Open;
    for (int32 Y = 0; Y < Walk.NY; ++Y)
    {
        TMap<FIntPoint, int32> Next;
        for (int32 X = 0; X < Walk.NX;)
        {
            if (!Covered[Y * Walk.NX + X])
            {
                ++X;
                continue;
            }
            int32 To = X;
            while (To < Walk.NX && Covered[Y * Walk.NX + To]) ++To;
            const FIntPoint Span(X, To);
            const int32* Prior = Open.Find(Span);
            const int32 Index = Prior ? *Prior : OutInside.Add(FIntRect(Walk.Cell(X, Y, W, D).Min, Walk.Cell(To - 1, Y, W, D).Max));
            OutInside[Index].Max.Y = Walk.Cell(X, Y, W, D).Max.Y;
            Next.Add(Span, Index);
            X = To;
        }
        Open = MoveTemp(Next);
    }
}
} // namespace

bool Walks(const FBuilt& B, const FLayoutSpec& Spec, const FWalk& Walk, const McpCpSat::FResult& R, TArray<FWalkCut>& OutCuts)
{
    if (!Walk.IsOn()) return true;
    // The cells free on what was laid, the blocks stood on, and the blocks walked from the doors.
    TArray<bool> Free = Walk.Open;
    for (int32 I = 0; I < B.X.Num(); ++I)
    {
        const bool bOdd = R.True(B.Odd[I]);
        const int32 X = static_cast<int32>(R.Value(B.X[I])), Y = static_cast<int32>(R.Value(B.Y[I]));
        const FIntRect Box(X, Y, X + (bOdd ? B.Size[I].Y : B.Size[I].X), Y + (bOdd ? B.Size[I].X : B.Size[I].Y));
        for (int32 CY = FMath::Max(0, Box.Min.Y / Walk.C); CY < Walk.NY && CY * Walk.C < Box.Max.Y; ++CY)
        {
            for (int32 CX = FMath::Max(0, Box.Min.X / Walk.C); CX < Walk.NX && CX * Walk.C < Box.Max.X; ++CX)
            {
                Free[CY * Walk.NX + CX] &= !FWalk::Meets(Box, Walk.Cell(CX, CY, B.W, B.D));
            }
        }
    }
    const int32 Blocks = Walk.BX * Walk.BY;
    TArray<bool> Stood, Could, Walked;
    Stood.Init(true, Blocks);
    Could.Init(true, Blocks);
    Walked.Init(false, Blocks);
    TArray<int32> Queue;
    for (int32 Block = 0; Block < Blocks; ++Block)
    {
        Walk.ForCells(Block, [&](int32 Cell) {
            Stood[Block] &= Free[Cell];
            Could[Block] &= Walk.Open[Cell];
        });
        if (Stood[Block] && Walk.Door[Block])
        {
            Walked[Block] = true;
            Queue.Add(Block);
        }
    }
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 X = Queue[Head] % Walk.BX, Y = Queue[Head] / Walk.BX;
        for (const FIntPoint& To : {FIntPoint(X + 1, Y), FIntPoint(X - 1, Y), FIntPoint(X, Y + 1), FIntPoint(X, Y - 1)})
        {
            const int32 Next = To.Y * Walk.BX + To.X;
            if (To.X < 0 || To.Y < 0 || To.X >= Walk.BX || To.Y >= Walk.BY || Walked[Next] || !Stood[Next]) continue;
            Walked[Next] = true;
            Queue.Add(Next);
        }
    }
    // R0 and the regions grown from it, each with its exits and floor; grown until it stops growing or the layers are spent.
    constexpr int32 Layers = 4;
    TArray<TArray<int32>> Exits;
    TArray<TArray<FIntRect>> Inside;
    TArray<bool> Region = Walked;
    for (int32 Layer = 0; Layer < Layers; ++Layer)
    {
        CutOf(Walk, B.W, B.D, Region, Could, Exits.AddDefaulted_GetRef(), Inside.AddDefaulted_GetRef());
        TArray<bool> Wider = Grown(Walk, Region, Could);
        if (Wider == Region) break;
        Region = MoveTemp(Wider);
    }
    bool bAll = true;
    for (int32 I = 0; I < B.ReachOf.Num(); ++I)
    {
        if (!R.True(B.ReachOf[I])) continue;
        const TArray<int32>& Z = B.Zone[I];
        const FIntRect Zone(static_cast<int32>(R.Value(Z[0])), static_cast<int32>(R.Value(Z[2])), static_cast<int32>(R.Value(Z[1])), static_cast<int32>(R.Value(Z[3])));
        const auto MeetsZone = [&](const FIntRect& Box) { return FWalk::Meets(Box, Zone); };
        if (Inside[0].ContainsByPredicate(MeetsZone)) continue;
        bAll = false;
        // The cut on R0, then on each grown region up to the first whose floor meets the zone where it is now.
        for (int32 Layer = 0; Layer < Exits.Num(); ++Layer)
        {
            FWalkCut& Cut = OutCuts.AddDefaulted_GetRef();
            Cut.Item = I;
            Cut.Exits = Exits[Layer];
            Cut.Inside = Inside[Layer];
            if (Inside[Layer].ContainsByPredicate(MeetsZone)) break;
        }
    }
    return bAll;
}
} // namespace McpInterior
