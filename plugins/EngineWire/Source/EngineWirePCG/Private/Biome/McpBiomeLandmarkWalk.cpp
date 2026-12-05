// Copyright (c) 2025 EngineWire Contributors
//
// The walk to each landmark (McpBiomeLandmarks.h): a breadth-first search over the ground grid, eight ways, through
// samples on ground no steeper than the walk slope and off every footprint, from the open ground at each start.

#include "Biome/McpBiomeLandmarkGrid.h"
#include "Biome/McpBiomeLandmarks.h"

namespace McpBiome
{
namespace
{
// The samples a walk may step on; OutBy (when asked) names the landmark whose footprint closes a sample, else INDEX_NONE.
TArray<uint8> OpenGround(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, const TArray<uint8>& Blocked, TArray<int32>* OutBy = nullptr)
{
    const FGround& Ground = Plan.Ground;
    const int32 Count = Ground.Width * Ground.Height;
    TArray<uint8> Open;
    Open.Init(0, Count);
    if (OutBy)
    {
        OutBy->Init(INDEX_NONE, Count);
    }
    for (int32 Index = 0; Index < Count; ++Index)
    {
        Open[Index] = Ground.Valid[Index] && SlopeDeg(Ground.Normal[Index]) <= Plan.WalkSlopeDeg && !(Blocked.IsValidIndex(Index) && Blocked[Index]);
    }
    for (int32 L = 0; L < At.Num(); ++L)
    {
        LandmarkGrid::ForFootprint(Ground, At[L], Plan.Landmarks[L].RadiusCm - 0.71 * Ground.Cell, [&](int32 Index)
        {
            if (OutBy && Open[Index])
            {
                (*OutBy)[Index] = L;
            }
            Open[Index] = 0;
            return true;
        }, true);
    }
    return Open;
}
} // namespace

TArray<int32> Walling(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, int32 L)
{
    // The open ground beside L and all it joins: no start is in it (L is not reached), so what closes it in is fixed
    // ground and the footprints along its rim. While those landmarks and L stand where they are, it stays closed.
    const FGround& Ground = Plan.Ground;
    TArray<int32> By;
    const TArray<uint8> Open = OpenGround(Plan, At, TArray<uint8>(), &By);
    TArray<uint8> Seen;
    Seen.Init(0, Open.Num());
    TArray<int32> Queue;
    LandmarkGrid::ForFootprint(Ground, At[L], Plan.Landmarks[L].RadiusCm + Ground.Cell, [&](int32 Index)
    {
        if (Open[Index] && !Seen[Index])
        {
            Seen[Index] = 1;
            Queue.Add(Index);
        }
        return true;
    }, true);
    TSet<int32> Rim;
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 Index = Queue[Head], X = Index % Ground.Width, Y = Index / Ground.Width;
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                const int32 NX = X + DX, NY = Y + DY, Next = NY * Ground.Width + NX;
                if (NX < 0 || NY < 0 || NX >= Ground.Width || NY >= Ground.Height || Seen[Next])
                {
                    continue;
                }
                if (Open[Next])
                {
                    Seen[Next] = 1;
                    Queue.Add(Next);
                }
                else if (By[Next] != INDEX_NONE && By[Next] != L)
                {
                    Rim.Add(By[Next]);
                }
            }
        }
    }
    return Rim.Array();
}

TArray<TArray<int32>> Walk(const FLandmarkPlan& Plan, const TArray<FVector2D>& At, const TArray<uint8>& Blocked, TArray<bool>& OutReached, TArray<uint8>* OutVisited)
{
    using namespace LandmarkGrid;
    const FGround& Ground = Plan.Ground;
    const int32 Count = Ground.Width * Ground.Height;
    TArray<uint8> Open = OpenGround(Plan, At, Blocked);
    TArray<int32> From;
    From.Init(INDEX_NONE - 1, Count);  // unvisited; INDEX_NONE marks a start
    TArray<int32> Queue;
    // A walk starts on the open ground nearest each start: a road's own surface may be no ground (its mesh an obstacle),
    // so the verge within its clearance and a cell more counts.
    const auto Start = [&](const FVector2D& Where, double Reach)
    {
        ForFootprint(Ground, Where, Reach, [&](int32 Index)
        {
            if (Open[Index] && From[Index] == INDEX_NONE - 1)
            {
                From[Index] = INDEX_NONE;
                Queue.Add(Index);
            }
            return true;
        }, true);
        const int32 Index = IndexOf(Ground, Where);
        if (Index != INDEX_NONE && Open[Index] && From[Index] == INDEX_NONE - 1)
        {
            From[Index] = INDEX_NONE;
            Queue.Add(Index);
        }
    };
    for (const FVector& Each : Plan.WalkFrom)
    {
        Start(FVector2D(Each), 0.0);
    }
    for (int32 R = 0; Plan.WalkFrom.Num() == 0 && R < Plan.Roads.Num(); ++R)
    {
        for (const FVector& Point : Plan.Roads[R].Points)
        {
            Start(FVector2D(Point), Plan.Roads[R].ClearanceCm + Ground.Cell);
        }
    }
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 Index = Queue[Head], X = Index % Ground.Width, Y = Index / Ground.Width;
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                const int32 NX = X + DX, NY = Y + DY, Next = NY * Ground.Width + NX;
                if (NX >= 0 && NY >= 0 && NX < Ground.Width && NY < Ground.Height && Open[Next] && From[Next] == INDEX_NONE - 1)
                {
                    From[Next] = Index;
                    Queue.Add(Next);
                }
            }
        }
    }
    if (OutVisited)
    {
        for (int32 Index = 0; Index < Count; ++Index)
        {
            (*OutVisited)[Index] = From[Index] != INDEX_NONE - 1;
        }
    }
    TArray<TArray<int32>> Paths;
    OutReached.Init(false, At.Num());
    for (int32 L = 0; L < At.Num(); ++L)
    {
        TArray<int32>& Path = Paths.AddDefaulted_GetRef();
        if (!Plan.Landmarks[L].bReachable)
        {
            OutReached[L] = true;
            continue;
        }
        // Beside it: a sample just off its footprint the walk reached.
        int32 Door = INDEX_NONE;
        ForFootprint(Ground, At[L], Plan.Landmarks[L].RadiusCm + Ground.Cell, [&](int32 Index)
        {
            Door = Door == INDEX_NONE && From[Index] != INDEX_NONE - 1 && FVector2D::Distance(SampleAt(Ground, Index), At[L]) >= Plan.Landmarks[L].RadiusCm - 0.71 * Ground.Cell ? Index : Door;
            return true;
        }, true);
        for (int32 Step = Door; Step != INDEX_NONE; Step = From[Step])
        {
            Path.Add(Step);
        }
        OutReached[L] = Door != INDEX_NONE;
    }
    return Paths;
}

TArray<uint8> Walkable(const FLandmarkPlan& Plan)
{
    TArray<bool> Reached;
    TArray<uint8> Mask;
    Mask.Init(0, Plan.Ground.Width * Plan.Ground.Height);
    Walk(Plan, TArray<FVector2D>(), TArray<uint8>(), Reached, &Mask);
    return Mask;
}

bool Beside(const FLandmarkPlan& Plan, int32 L, const FVector2D& At, const TArray<uint8>& Mask)
{
    using namespace LandmarkGrid;
    bool bAny = false;
    const double Inner = Plan.Landmarks[L].RadiusCm - 0.71 * Plan.Ground.Cell;
    ForFootprint(Plan.Ground, At, Plan.Landmarks[L].RadiusCm + Plan.Ground.Cell, [&](int32 Index)
    {
        bAny |= Mask[Index] && FVector2D::Distance(SampleAt(Plan.Ground, Index), At) >= Inner;
        return !bAny;
    }, true);
    return bAny;
}
} // namespace McpBiome
