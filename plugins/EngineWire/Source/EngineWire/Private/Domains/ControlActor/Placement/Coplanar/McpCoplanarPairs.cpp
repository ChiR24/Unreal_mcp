// Copyright (c) 2025 EngineWire Contributors
//
// Which faces of a level lie in one plane. Two pieces are compared where their boxes touch, and of their faces only those
// that reach into the other's box: a wall of thousands of rounded cubes, each with some two hundred flat faces, comes to a
// handful a joint. (A table of every face by its plane asked 81 places for each and did not get through such a wall in 20 s.)

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace McpCoplanar
{
namespace
{
// The faces of Piece that reach into Box: only those can meet a face of what fills it.
void FacesReaching(const FMcpCoplanarPiece& Piece, const FBox& Box, TArray<int32>& Out)
{
    Out.Reset();
    const FBox Near = Box.ExpandBy(McpCoplanarPlaneTolerance);
    for (int32 At = 0; At < Piece.Faces.Num(); ++At)
    {
        const FMcpCoplanarFace& Face = Piece.Faces[At];
        const FVector Half = Face.U.GetAbs() * Face.HalfU + Face.V.GetAbs() * Face.HalfV;
        if (ReachesInto(FBox(Face.Center - Half, Face.Center + Half), Near))
        {
            Out.Add(At);
        }
    }
}

// Largest overlap first, equal ones in the order of their pieces and faces, whichever way the search ran.
TTuple<double, int32, int32, int32, int32> PairOrder(const FMcpCoplanarPair& Pair)
{
    return Pair.Piece < Pair.Other ? MakeTuple(-Pair.OverlapArea, Pair.Piece, Pair.Face, Pair.Other, Pair.OtherFace)
                                   : MakeTuple(-Pair.OverlapArea, Pair.Other, Pair.OtherFace, Pair.Piece, Pair.Face);
}

// Two undersides with something solid right below them are seen from nowhere: carpet trims whose bottoms lay in the
// carpet's plane on the floor were reported, and fixed, as flicker no camera could show.
bool HiddenUnderside(UWorld* World, const FVector& Normal, const FVector& Center, const AActor* A, const AActor* B)
{
    if (Normal.Z > -0.99)
    {
        return false;
    }
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpCoplanarUnderside), true);
    Params.AddIgnoredActor(A);
    Params.AddIgnoredActor(B);
    FHitResult Hit;
    return World->LineTraceSingleByChannel(Hit, Center + FVector(0.0, 0.0, 0.5), Center - FVector(0.0, 0.0, 2.0), ECC_Visibility, Params);
}
} // namespace

TArray<FMcpCoplanarPair> FindPairs(const TArray<FMcpCoplanarPiece>& Pieces, bool bBestOnly, FMcpCoplanarLimit* Limit)
{
    TArray<FMcpCoplanarPair> Pairs;
    TArray<int32> Mine, Theirs;
    ForNeighbours(Pieces, McpCoplanarPlaneTolerance, Limit, [&](int32 I, int32 J)
    {
        const FMcpCoplanarPiece& A = Pieces[I];
        const FMcpCoplanarPiece& B = Pieces[J];
        if (!A.bNamed && !B.bNamed)
        {
            return; // two pieces nobody asked about are no pair
        }
        FacesReaching(A, B.Bounds, Mine);
        FacesReaching(B, A.Bounds, Theirs);
        // The smaller piece is the one to move: nudging a pillar beats shifting the ground under the level.
        const bool bFirstSmaller = A.Volume <= B.Volume;
        int32 Best = INDEX_NONE;
        for (const int32 FaceA : Mine)
        {
            if (FMcpCoplanarLimit::IsOver(Limit)) // two faces that meet are compared triangle by triangle
            {
                return;
            }
            for (const int32 FaceB : Theirs)
            {
                FMcpCoplanarMeet Meet;
                if (!FacesInOnePlane(A.Faces[FaceA], B.Faces[FaceB], Meet))
                {
                    continue;
                }
                FMcpCoplanarPair Pair;
                Pair.Piece = bFirstSmaller ? I : J;
                Pair.Other = bFirstSmaller ? J : I;
                Pair.Face = bFirstSmaller ? FaceA : FaceB;
                Pair.OtherFace = bFirstSmaller ? FaceB : FaceA;
                Pair.Normal = A.Faces[FaceA].Normal;
                Pair.Gap = Meet.Gap;
                Pair.OverlapU = Meet.U;
                Pair.OverlapV = Meet.V;
                Pair.OverlapArea = Meet.Area;
                Pair.PatchCenter = Meet.Center;
                Pair.FaceArea = Pieces[Pair.Piece].Faces[Pair.Face].Area;
                if (!bBestOnly || Best == INDEX_NONE)
                {
                    Best = Pairs.Add(Pair);
                }
                else if (Pair.OverlapArea > Pairs[Best].OverlapArea)
                {
                    Pairs[Best] = Pair;
                }
            }
        }
    });
    Pairs.Sort([](const FMcpCoplanarPair& A, const FMcpCoplanarPair& B) { return PairOrder(A) < PairOrder(B); });
    return Pairs;
}

TArray<FMcpCoplanarPair> FindVisiblePairs(UWorld* World, const TArray<FMcpCoplanarPiece>& Pieces, bool bBestOnly, FMcpCoplanarLimit* Limit)
{
    TArray<FMcpCoplanarPair> Pairs = FindPairs(Pieces, bBestOnly, Limit);
    Pairs.RemoveAll([World, &Pieces](const FMcpCoplanarPair& Pair)
    { return HiddenUnderside(World, Pair.Normal, Pair.PatchCenter, Pieces[Pair.Piece].Actor, Pieces[Pair.Other].Actor); });
    return Pairs;
}

TArray<FMcpCoplanarHit> FindCoplanarFaces(UWorld* World, const FString& NameFilter, const TArray<AActor*>* Focus, FString* OutNote,
                                          FMcpCoplanarLimit* Limit)
{
    TArray<FMcpCoplanarHit> Hits;
    if (!World) { return Hits; }
    // Reading may take part of the time only, so what was read by then is compared: all of it spent on reading found nothing.
    FMcpCoplanarLimit Reading(Limit ? 0.6 * Limit->Seconds : 0.0);
    const TArray<FMcpCoplanarPiece> Pieces = CollectPieces(World, NameFilter, Focus, OutNote, Limit ? &Reading : nullptr);
    const TArray<FMcpCoplanarPair> Pairs = FindVisiblePairs(World, Pieces, true, Limit);
    if (Limit) { Limit->bOver |= Reading.bOver; }
    for (const FMcpCoplanarPair& Pair : Pairs)
    {
        FMcpCoplanarHit& Hit = Hits.AddDefaulted_GetRef();
        Hit.Actor = Pieces[Pair.Piece].Actor;
        Hit.OtherActor = Pieces[Pair.Other].Actor;
        Hit.Component = Pieces[Pair.Piece].Component->GetName();
        Hit.OtherComponent = Pieces[Pair.Other].Component->GetName();
        Hit.Instance = Pieces[Pair.Piece].Instance;
        Hit.OtherInstance = Pieces[Pair.Other].Instance;
        Hit.Normal = Pair.Normal;
        Hit.Gap = Pair.Gap;
        Hit.OverlapU = Pair.OverlapU;
        Hit.OverlapV = Pair.OverlapV;
        Hit.OverlapArea = Pair.OverlapArea;
    }
    return Hits;
}
} // namespace McpCoplanar
