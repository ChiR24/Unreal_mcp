// Copyright (c) 2025 EngineWire Contributors
//
// Which faces of a level lie in one plane. Every face is hashed by its plane (the way it faces and how far its plane
// lies from the origin), so a face is only ever compared with faces in about the same plane, however many pieces
// their boxes touch: a room shell of hundreds of flat regions, or a kit of tiles, is not compared region by region.
// Within one plane the faces sit in a grid of cells as wide as two pieces, so the thousands of props standing on one
// floor, every one of their bottoms in the floor's plane, are each compared with their neighbours, not with each other.

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace McpCoplanar
{
namespace
{
constexpr double PairNormalBins = 64.0; // a bin about a degree wide; FacesInOnePlane wants normals within two

struct FPlaneKey
{
    int32 X = 0, Y = 0, Z = 0, D = 0;
    bool operator==(const FPlaneKey& Other) const { return X == Other.X && Y == Other.Y && Z == Other.Z && D == Other.D; }
    // The int32 hashes are named from the global namespace (see McpExplore::FCellKey).
    friend uint32 GetTypeHash(const FPlaneKey& Key)
    {
        return HashCombine(HashCombine(::GetTypeHash(Key.X), ::GetTypeHash(Key.Y)), HashCombine(::GetTypeHash(Key.Z), ::GetTypeHash(Key.D)));
    }
};

// A plane and a cell of the grid in it.
struct FCellKey
{
    FPlaneKey Plane;
    FIntVector Cell;
    bool operator==(const FCellKey& Other) const { return Plane == Other.Plane && Cell == Other.Cell; }
    friend uint32 GetTypeHash(const FCellKey& Key)
    {
        const FPlaneKey& P = Key.Plane;
        const uint32 PlaneHash = HashCombine(HashCombine(::GetTypeHash(P.X), ::GetTypeHash(P.Y)), HashCombine(::GetTypeHash(P.Z), ::GetTypeHash(P.D)));
        return HashCombine(PlaneHash, HashCombine(::GetTypeHash(Key.Cell.X), HashCombine(::GetTypeHash(Key.Cell.Y), ::GetTypeHash(Key.Cell.Z))));
    }
};

constexpr int32 MaxCellsPerPiece = 64; // a larger piece (the ground under a level) is met by every face in its plane, and a plane of fewer faces needs no grid

using FFaceRef = TPair<int32, int32>; // (piece, face)

// Twice the median piece's size: most pieces fill one or two cells.
double CellSizeOf(const TArray<FMcpCoplanarPiece>& Pieces)
{
    TArray<double> Sizes;
    for (const FMcpCoplanarPiece& Piece : Pieces)
    {
        if (Piece.Bounds.IsValid)
        {
            Sizes.Add(Piece.Bounds.GetSize().GetMax());
        }
    }
    if (Sizes.IsEmpty())
    {
        return 100.0;
    }
    const int32 Middle = Sizes.Num() / 2;
    Sizes.Sort();
    return FMath::Max(50.0, 2.0 * Sizes[Middle]);
}

// The cells Box covers, false when it covers more than MaxCellsPerPiece.
bool CellsOf(const FBox& Box, double Size, FIntVector& Lo, FIntVector& Hi)
{
    if (!Box.IsValid)
    {
        return false;
    }
    Lo = FIntVector(FMath::FloorToInt(Box.Min.X / Size), FMath::FloorToInt(Box.Min.Y / Size), FMath::FloorToInt(Box.Min.Z / Size));
    Hi = FIntVector(FMath::FloorToInt(Box.Max.X / Size), FMath::FloorToInt(Box.Max.Y / Size), FMath::FloorToInt(Box.Max.Z / Size));
    const int64 Count = int64(Hi.X - Lo.X + 1) * int64(Hi.Y - Lo.Y + 1) * int64(Hi.Z - Lo.Z + 1);
    return Count <= MaxCellsPerPiece;
}

FPlaneKey KeyOf(const FMcpCoplanarFace& Face)
{
    // The 32-bit round by name: RoundToInt of a double answers 64 bits, which a braced int32 does not take.
    return {FMath::RoundToInt32(Face.Normal.X * PairNormalBins), FMath::RoundToInt32(Face.Normal.Y * PairNormalBins),
            FMath::RoundToInt32(Face.Normal.Z * PairNormalBins),
            FMath::RoundToInt32(FVector::DotProduct(Face.Normal, Face.Center) / (2.0 * McpCoplanarPlaneTolerance))};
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
    const double Size = CellSizeOf(Pieces);
    TMap<FPlaneKey, TArray<FFaceRef>> Planes;   // plane -> every face in it
    TMap<FPlaneKey, TArray<FFaceRef>> Oversize; // crowded plane -> the faces of pieces too large for the grid
    TMap<FCellKey, TArray<FFaceRef>> Cells;
    for (int32 Piece = 0; Piece < Pieces.Num() && !FMcpCoplanarLimit::IsOver(Limit); ++Piece)
    {
        for (int32 Face = 0; Face < Pieces[Piece].Faces.Num(); ++Face)
        {
            Planes.FindOrAdd(KeyOf(Pieces[Piece].Faces[Face])).Emplace(Piece, Face);
        }
    }
    // The grid is for the crowded planes. A curved mesh has a plane of its own for most of its triangles, and filing each in,
    // and looking for it in, every cell its piece covers costs far more than reading the few faces of its plane.
    for (const TPair<FPlaneKey, TArray<FFaceRef>>& Plane : Planes)
    {
        for (int32 At = 0; At < Plane.Value.Num() && Plane.Value.Num() > MaxCellsPerPiece && !FMcpCoplanarLimit::IsOver(Limit); ++At)
        {
            const FFaceRef& Ref = Plane.Value[At];
            FIntVector Lo, Hi;
            if (!CellsOf(Pieces[Ref.Key].Bounds.ExpandBy(McpCoplanarPlaneTolerance), Size, Lo, Hi))
            {
                Oversize.FindOrAdd(Plane.Key).Add(Ref);
                continue;
            }
            for (int32 X = Lo.X; X <= Hi.X; ++X)
                for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
                    for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
                    {
                        Cells.FindOrAdd({Plane.Key, FIntVector(X, Y, Z)}).Add(Ref);
                    }
        }
    }
    TArray<FMcpCoplanarPair> Pairs;
    TMap<TPair<int32, int32>, int32> BestOf; // with bBestOnly: (lower piece, other) -> its largest pair so far
    TSet<FFaceRef> Met;                       // the faces one face was already compared with, met in several cells
    for (int32 I = 0; I < Pieces.Num(); ++I)
    {
        const FMcpCoplanarPiece& A = Pieces[I];
        if (!A.bNamed)
        {
            continue; // two pieces nobody asked about are no pair, so a named one meets each of its own
        }
        const FBox Reach = A.Bounds.ExpandBy(McpCoplanarPlaneTolerance);
        FIntVector Lo, Hi;
        const bool bGridded = CellsOf(Reach, Size, Lo, Hi);
        for (int32 FaceA = 0; FaceA < A.Faces.Num() && !FMcpCoplanarLimit::IsOver(Limit); ++FaceA)
        {
            Met.Reset();
            const auto Consider = [&](const FFaceRef& Ref)
            {
                const int32 J = Ref.Key;
                // Each pair once (two named pieces from the lower one), never a piece with itself.
                if (J == I || (J < I && Pieces[J].bNamed) || !Reach.Intersect(Pieces[J].Bounds))
                {
                    return;
                }
                bool bMet = false;
                Met.Add(Ref, &bMet);
                if (bMet || FMcpCoplanarLimit::IsOver(Limit)) // the comparison below reads every triangle of both
                {
                    return;
                }
                // Measured from the lower piece, whichever of the two is named.
                const FFaceRef Mine(I, FaceA);
                const FFaceRef& P = I < J ? Mine : Ref;
                const FFaceRef& Q = I < J ? Ref : Mine;
                FMcpCoplanarMeet Meet;
                if (!FacesInOnePlane(Pieces[P.Key].Faces[P.Value], Pieces[Q.Key].Faces[Q.Value], Meet))
                {
                    return;
                }
                // The smaller piece is the one to move: nudging a pillar beats shifting the ground under the level.
                const bool bFirstSmaller = Pieces[P.Key].Volume <= Pieces[Q.Key].Volume;
                FMcpCoplanarPair Pair;
                Pair.Piece = bFirstSmaller ? P.Key : Q.Key;
                Pair.Other = bFirstSmaller ? Q.Key : P.Key;
                Pair.Face = bFirstSmaller ? P.Value : Q.Value;
                Pair.OtherFace = bFirstSmaller ? Q.Value : P.Value;
                Pair.Normal = Pieces[P.Key].Faces[P.Value].Normal;
                Pair.Gap = Meet.Gap;
                Pair.OverlapU = Meet.U;
                Pair.OverlapV = Meet.V;
                Pair.OverlapArea = Meet.Area;
                Pair.PatchCenter = Meet.Center;
                Pair.FaceArea = Pieces[Pair.Piece].Faces[Pair.Face].Area;
                if (!bBestOnly)
                {
                    Pairs.Add(Pair);
                    return;
                }
                const TPair<int32, int32> Both(P.Key, Q.Key);
                const int32* Known = BestOf.Find(Both);
                if (!Known)
                {
                    BestOf.Add(Both, Pairs.Add(Pair));
                }
                else if (Pair.OverlapArea > Pairs[*Known].OverlapArea)
                {
                    Pairs[*Known] = Pair;
                }
            };
            const FPlaneKey Key = KeyOf(A.Faces[FaceA]);
            for (int32 Probe = 0; Probe < 81; ++Probe)
            {
                const FPlaneKey Near{Key.X + Probe % 3 - 1, Key.Y + (Probe / 3) % 3 - 1, Key.Z + (Probe / 9) % 3 - 1, Key.D + Probe / 27 - 1};
                const TArray<FFaceRef>* InPlane = Planes.Find(Near);
                if (!InPlane)
                {
                    continue;
                }
                if (!bGridded || InPlane->Num() <= MaxCellsPerPiece)
                {
                    for (const FFaceRef& Ref : *InPlane)
                    {
                        Consider(Ref);
                    }
                    continue;
                }
                if (const TArray<FFaceRef>* Large = Oversize.Find(Near))
                {
                    for (const FFaceRef& Ref : *Large)
                    {
                        Consider(Ref);
                    }
                }
                for (int32 X = Lo.X; X <= Hi.X; ++X)
                    for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
                        for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
                            if (const TArray<FFaceRef>* InCell = Cells.Find({Near, FIntVector(X, Y, Z)}))
                            {
                                for (const FFaceRef& Ref : *InCell)
                                {
                                    Consider(Ref);
                                }
                            }
            }
        }
    }
    Pairs.StableSort([](const FMcpCoplanarPair& A, const FMcpCoplanarPair& B) { return A.OverlapArea > B.OverlapArea; });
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
