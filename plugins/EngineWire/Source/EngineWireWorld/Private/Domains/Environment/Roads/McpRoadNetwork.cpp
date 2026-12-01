// Copyright (c) 2025 EngineWire Contributors
//
// Lazy Kruskal over candidate roads (McpRoadNetwork.h).

#include "Domains/Environment/Roads/McpRoadNetwork.h"

namespace McpRoadNetwork
{
FPlanner::FPlanner(const TArray<FVector2D>& InSites, int32 Nearest) : Sites(InSites)
{
    for (int32 Site = 0; Site < Sites.Num(); ++Site)
    {
        Parent.Add(Site);
    }
    for (int32 Site = 0; Site < Sites.Num(); ++Site)
    {
        TArray<int32> Others;
        for (int32 Other = 0; Other < Sites.Num(); ++Other)
        {
            if (Other != Site)
            {
                Others.Add(Other);
            }
        }
        Others.Sort([&](int32 L, int32 R) { return FVector2D::DistSquared(Sites[Site], Sites[L]) < FVector2D::DistSquared(Sites[Site], Sites[R]); });
        for (int32 Index = 0; Index < FMath::Min(Nearest, Others.Num()); ++Index)
        {
            Offer(Site, Others[Index]);
        }
    }
}

int32 FPlanner::Find(int32 Site)
{
    while (Parent[Site] != Site)
    {
        Parent[Site] = Parent[Parent[Site]];
        Site = Parent[Site];
    }
    return Site;
}

void FPlanner::Offer(int32 A, int32 B)
{
    if (!Offered.Contains(Id(A, B)))
    {
        Offered.Add(Id(A, B));
        Heap.HeapPush({FVector2D::Distance(Sites[A], Sites[B]), {FMath::Min(A, B), FMath::Max(A, B)}, false}, &FPlanner::Sooner);
    }
}

// Groups left apart: each pair of them offered its nearest pair of sites not yet tried. False when none is left.
bool FPlanner::Bridge()
{
    const TArray<TArray<int32>> Apart = Groups();
    bool bOffered = false;
    for (int32 G = 0; G < Apart.Num(); ++G)
    {
        for (int32 H = G + 1; H < Apart.Num(); ++H)
        {
            FPair Best{INDEX_NONE, INDEX_NONE};
            for (int32 A : Apart[G])
            {
                for (int32 B : Apart[H])
                {
                    const bool bNearer = Best.A == INDEX_NONE || FVector2D::DistSquared(Sites[A], Sites[B]) < FVector2D::DistSquared(Sites[Best.A], Sites[Best.B]);
                    Best = !Offered.Contains(Id(A, B)) && bNearer ? FPair{A, B} : Best;
                }
            }
            if (Best.A != INDEX_NONE)
            {
                Offer(Best.A, Best.B);
                bOffered = true;
            }
        }
    }
    return bOffered;
}

bool FPlanner::Next(FPair& OutPair)
{
    while (!bPending)
    {
        if (Heap.Num() == 0 && (Groups().Num() <= 1 || !Bridge()))
        {
            return false;
        }
        FCandidate Top;
        Heap.HeapPop(Top, &FPlanner::Sooner);
        if (Find(Top.Pair.A) == Find(Top.Pair.B))
        {
            continue;  // already joined by shorter roads: Kruskal would pass it over, so its road is never searched
        }
        if (Top.bKnown)
        {
            // No other candidate's line, so no other road, is shorter: the next edge of the tree.
            Parent[Find(Top.Pair.A)] = Find(Top.Pair.B);
            Taken.Add(Top.Pair);
            continue;
        }
        Pending = Top;
        bPending = true;
    }
    OutPair = Pending.Pair;
    return true;
}

void FPlanner::Resolve(double LengthCm)
{
    if (!bPending)
    {
        return;
    }
    bPending = false;
    ++Searched;
    if (LengthCm < 0.0)
    {
        Refused.Add(Pending.Pair);
        return;
    }
    Pending.Key = FMath::Max(LengthCm, Pending.Key);
    Pending.bKnown = true;
    Heap.HeapPush(Pending, &FPlanner::Sooner);
}

TArray<TArray<int32>> FPlanner::Groups()
{
    TMap<int32, int32> Slot;
    TArray<TArray<int32>> Out;
    for (int32 Site = 0; Site < Sites.Num(); ++Site)
    {
        const int32 Root = Find(Site);
        if (!Slot.Contains(Root))
        {
            Slot.Add(Root, Out.Num());
            Out.AddDefaulted();
        }
        Out[Slot[Root]].Add(Site);
    }
    return Out;
}
} // namespace McpRoadNetwork
