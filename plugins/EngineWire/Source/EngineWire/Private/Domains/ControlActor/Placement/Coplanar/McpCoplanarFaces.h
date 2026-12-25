// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Foundation/Spatial/McpPlanarRegions.h"
#include "HAL/PlatformTime.h"

class AActor;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UStaticMesh;
class UStaticMeshComponent;
class USplineMeshComponent;
class UWorld;

namespace McpCoplanar
{
// Planes closer than this are one plane to the depth buffer at play distance.
constexpr double McpCoplanarPlaneTolerance = 0.5;
// An overlap thinner than this is two faces meeting along an edge, not a patch anyone sees.
constexpr double McpCoplanarMinOverlap = 1.0;
// A pass moves a piece by the asked distance this often at most: what lies further is met on the next pass.
constexpr double McpCoplanarMostMoves = 8.0;
// An instanced mesh with more instances than this (foliage, scatter) is left out: each instance is a piece.
constexpr int32 McpCoplanarMaxInstances = 16384;

// How long a search may hold the editor: past it, it ends with the pairs found until then, and bOver says so. A block with
// rounded edges has hundreds of flat faces, and a wall of them thousands of blocks.
struct FMcpCoplanarLimit
{
    explicit FMcpCoplanarLimit(double InSeconds) : Seconds(InSeconds), Until(FPlatformTime::Seconds() + InSeconds) {}
    static bool IsOver(FMcpCoplanarLimit* Limit) { return Limit && (Limit->bOver = Limit->bOver || FPlatformTime::Seconds() > Limit->Until); }
    const double Seconds;
    const double Until;
    bool bOver = false;
};

// Two surfaces in one plane facing the same way: the depth test cannot order them, so where they overlap the
// picture flickers between the two (z-fighting). Pillars built flush with the ground block they stand in showed
// it all over a level while every other placement check passed.
struct FMcpCoplanarHit
{
    AActor* Actor = nullptr; // the smaller of the two pieces, the one to nudge
    AActor* OtherActor = nullptr;
    FString Component;
    FString OtherComponent;
    FVector Normal = FVector::ZeroVector; // the way both faces point
    double Gap = 0.0;                     // distance between the two planes
    double OverlapU = 0.0;
    double OverlapV = 0.0;
    double OverlapArea = 0.0;
    int32 Instance = INDEX_NONE;      // Component's instance, for an instanced mesh
    int32 OtherInstance = INDEX_NONE;
};

// The flat regions of every mesh a call reads, worked out once per mesh (McpPlanar::GroupRegions over LOD 0's drawn
// triangles, in mesh space); those of a mesh with a build key once for all calls. The reference lasts until the next call.
using FMcpRegionCache = TMap<const UStaticMesh*, TArray<McpPlanar::FRegion>>;
constexpr int64 McpCoplanarMaxKept = 4000000; // corners kept from call to call (48 MB); past it a call keeps its own
const TArray<McpPlanar::FRegion>& MeshRegions(const UStaticMesh* Mesh, FMcpRegionCache& Cache, int64 MaxKept = McpCoplanarMaxKept);

// One flat region of a mesh, in the world: its plane, the rectangle about it, and its triangles in that rectangle's
// frame, so how much two regions cover each other is measured on what is drawn, not on bounds.
struct FMcpCoplanarFace
{
    FVector Center = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    FVector U = FVector::ZeroVector;
    FVector V = FVector::ZeroVector;
    double HalfU = 0.0;
    double HalfV = 0.0;
    double Area = 0.0;
    TArray<FVector2D> Corners; // three per triangle, as (along U, along V) from Center
};

// One visible static mesh component, as the sides its mesh really fills. The pieces of one actor share Owner: moving
// the actor moves them all.
struct FMcpCoplanarPiece
{
    AActor* Actor = nullptr;
    const UStaticMeshComponent* Component = nullptr;
    int32 Owner = 0;
    FBox Bounds = FBox(ForceInit);
    double Volume = 0.0;
    bool bNamed = true;
    int32 Instance = INDEX_NONE; // the instance of an instanced mesh component this piece is, which moves on its own
    FString PinnedWhy;      // why this part cannot move on its own in its actor's Blueprint; empty when it can
    TArray<int32> Carried; // the pieces of its actor attached under it, which move when it moves as a part
    TArray<FMcpCoplanarFace, TInlineAllocator<6>> Faces;
};

// Whether a face with the box Face can share a patch wider than McpCoplanarMinOverlap both ways with what fills Box: turned
// any way, such a patch measures over 0.7 of that along two axes. The front of a block that touches the next one along an
// edge does not.
bool ReachesInto(const FBox& Face, const FBox& Box);

// The world box of Region under Transform.
FBox RegionBox(const McpPlanar::FRegion& Region, const FTransform& Transform);

// Adds Regions (a mesh's, in mesh space) under Transform to Piece's faces; with Near, only those that reach into one of its boxes.
void AddRegionFaces(const TArray<McpPlanar::FRegion>& Regions, const FTransform& Transform, FMcpCoplanarPiece& Piece,
                    const TArray<FBox>* Near = nullptr);

// Adds the faces of Spline's mesh as it draws them, bent along the spline.
void AddSplineFaces(const USplineMeshComponent* Spline, FMcpRegionCache& Cache, FMcpCoplanarPiece& Piece);

// Calls Met(A, B), A the lower index, for every two of Pieces whose boxes come within Reach of each other. They are swept
// along the axis they are spread over most, so tens of thousands of them are not compared box by box.
template <typename FMet>
void ForNeighbours(const TArray<FMcpCoplanarPiece>& Pieces, double Reach, FMcpCoplanarLimit* Limit, FMet&& Met)
{
    TArray<int32> Order;
    FVector Sum = FVector::ZeroVector, Squares = FVector::ZeroVector;
    for (int32 At = 0; At < Pieces.Num(); ++At)
    {
        if (Pieces[At].Bounds.IsValid)
        {
            const FVector Center = Pieces[At].Bounds.GetCenter();
            Order.Add(At);
            Sum += Center;
            Squares += Center * Center;
        }
    }
    const FVector Spread = Squares * Order.Num() - Sum * Sum; // of the middles: a sky dome's box is as wide every way
    const int32 Axis = Spread.X >= Spread.Y && Spread.X >= Spread.Z ? 0 : Spread.Y >= Spread.Z ? 1 : 2;
    Order.Sort([&Pieces, Axis](int32 A, int32 B) { return Pieces[A].Bounds.Min[Axis] < Pieces[B].Bounds.Min[Axis]; });
    for (int32 At = 0; At < Order.Num() && !FMcpCoplanarLimit::IsOver(Limit); ++At)
    {
        const FBox Box = Pieces[Order[At]].Bounds.ExpandBy(Reach);
        for (int32 Next = At + 1; Next < Order.Num() && Pieces[Order[Next]].Bounds.Min[Axis] <= Box.Max[Axis]; ++Next)
        {
            if (Box.Intersect(Pieces[Order[Next]].Bounds))
            {
                Met(FMath::Min(Order[At], Order[Next]), FMath::Max(Order[At], Order[Next]));
            }
        }
    }
}

// Where two faces meet in one plane: the gap between their planes, the patch both draw (its area, its size along the
// first face's U and V, its middle).
struct FMcpCoplanarMeet
{
    double Gap = 0.0;
    double U = 0.0;
    double V = 0.0;
    double Area = 0.0;
    FVector Center = FVector::ZeroVector;
};

// Whether B, moved by Shift, lies in A's plane, faces the same way and covers more than an edge's worth of it.
bool FacesInOnePlane(const FMcpCoplanarFace& A, const FMcpCoplanarFace& B, FMcpCoplanarMeet& Out, const FVector& Shift = FVector::ZeroVector);

// The faces of Piece that reach into Box: only those can meet a face of what fills it.
void FacesReaching(const FMcpCoplanarPiece& Piece, const FBox& Box, TArray<int32>& Out);

// Two faces in one plane: Face of Piece, the smaller piece and the one to nudge, and OtherFace of Other.
struct FMcpCoplanarPair
{
    int32 Piece = 0;
    int32 Face = 0;
    int32 Other = 0;
    int32 OtherFace = 0;
    FVector Normal = FVector::ZeroVector; // the way both faces point
    double Gap = 0.0;
    double OverlapU = 0.0;
    double OverlapV = 0.0;
    double OverlapArea = 0.0; // what the two faces cover in common
    double FaceArea = 0.0;    // the whole of Piece's face
    FVector PatchCenter = FVector::ZeroVector;
};

// The visible static mesh components of World that stand beside another, each instance of an instanced one a piece of its
// own and each spline mesh bent along its spline. A piece's faces are the flat regions of its mesh (a cube's sides, a
// ramp's slope, the floor inside a room shell), never the sides of a bounding box, and only those that reach another
// piece: nothing else can meet one. OutNote, when given, says what was left unread. With a NameFilter, a piece whose
// actor's label does not contain it is unnamed. With Focus, the focus actors are the named ones and only the pieces near
// them are measured: a spawn or a move costs its neighbourhood, not the level. A caller that then moves pieces says by how
// much at most (Moves), and gets the faces they could meet there as well.
TArray<FMcpCoplanarPiece> CollectPieces(UWorld* World, const FString& NameFilter, const TArray<AActor*>* Focus = nullptr,
                                        FString* OutNote = nullptr, FMcpCoplanarLimit* Limit = nullptr, double Moves = 0.0);

// Every face pair in one plane among Pieces, largest overlap first, leaving out pairs of two unnamed pieces. With
// bBestOnly, only the largest pair of each two pieces.
TArray<FMcpCoplanarPair> FindPairs(const TArray<FMcpCoplanarPiece>& Pieces, bool bBestOnly, FMcpCoplanarLimit* Limit = nullptr);

// FindPairs without the pairs no camera can see.
TArray<FMcpCoplanarPair> FindVisiblePairs(UWorld* World, const TArray<FMcpCoplanarPiece>& Pieces, bool bBestOnly,
                                          FMcpCoplanarLimit* Limit = nullptr);

// Every coplanar pair of pieces among the visible static mesh components of World, largest overlap first, as
// CollectPieces reads them.
ENGINEWIRE_API TArray<FMcpCoplanarHit> FindCoplanarFaces(UWorld* World, const FString& NameFilter,
                                          const TArray<AActor*>* Focus = nullptr, FString* OutNote = nullptr,
                                          FMcpCoplanarLimit* Limit = nullptr);

// One actor's coplanar faces, ready for a placement report: its worst pair in words, every pair as data.
struct FMcpCoplanarReport
{
    AActor* Actor = nullptr;
    double Severity = 0.0; // side of the worst overlapping patch, in world units
    FString Issue;
    TArray<TSharedPtr<FJsonValue>> Faces;
};

// FindCoplanarFaces grouped by the actor to nudge, worst first; a search past 20 s ends there, as OutNote says.
TArray<FMcpCoplanarReport> ReportCoplanarFaces(UWorld* World, const FString& NameFilter, FString* OutNote = nullptr);

// The pairs that touch the actors a spawn or a move placed, written into each one's placement row (coplanarFaces, and
// the largest pair in placementWarning), one scan of their neighbourhood for the whole call. Only audit_placement
// looked, so a room shell built with its walls up to the ceiling's top flickered while every spawn and move answered
// clean. Returns the rows that had no warning before. Past Seconds the scan ends, and a warning of Reply says so.
int32 AddCoplanarToRows(const TMap<AActor*, TSharedPtr<FJsonObject>>& Rows, const TSharedPtr<FJsonObject>& Reply, double Seconds = 2.0);

// The world axis (0 X, 1 Y, 2 Z) a face normal points along (|Normal[Axis]| > 0.99), or INDEX_NONE for a slanted face.
int32 McpCoplanarWorldAxis(const FVector& Normal);

// "+X" for a face that points along an axis, so it reads like the gizmo arrows.
FString DescribeDirection(const FVector& Normal);

// One move of a fix_coplanar pass: Piece's actor goes Delta, or Piece alone when the pair is two parts of one actor.
struct FMcpCoplanarMove
{
    int32 Pair = 0;
    int32 Piece = 0;
    FVector Delta = FVector::ZeroVector;
};

// One pass planned: the moves in the order made, where each piece ends up, and each pair no move parts, with why.
struct FMcpCoplanarSettle
{
    TArray<FMcpCoplanarMove> Moves;
    TArray<FVector> Offsets;
    TArray<TPair<int32, FString>> Left;
};

// One fix_coplanar pass over Pairs, largest first, each move made on the plan so far: a move is kept only when it
// parts its pair and the piece it moves meets no face it did not meet before. Past Limit the pairs not reached are left.
FMcpCoplanarSettle SettleCoplanar(const TArray<FMcpCoplanarPiece>& Pieces, const TArray<FMcpCoplanarPair>& Pairs,
                                  double Distance, FMcpCoplanarLimit* Limit = nullptr);

// control_actor fix_coplanar: moves the actor of every coplanar pair a unit so one surface is clearly in front.
bool HandleFixCoplanar(UEngineWireSubsystem* Bridge, const FString& RequestId,
                       const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

// Readies the pairs inside one actor for a pass: only the first placed copy of a Blueprint is planned (one template
// edit fixes every copy), and a part its Blueprint cannot move on its own is pinned, with why. PinnedBlueprints holds
// the Blueprints an earlier pass edited or could not edit.
void PrepareParts(TArray<FMcpCoplanarPiece>& Pieces, TArray<FMcpCoplanarPair>& Pairs,
                  const TMap<FString, FString>& PinnedBlueprints);

// One planned move of a Blueprint part, in the world.
struct FMcpPartMove
{
    AActor* Actor = nullptr;
    const UStaticMeshComponent* Component = nullptr;
    FVector Delta = FVector::ZeroVector;
    FString Off; // the part it moves off
};

// Moves each part in its Blueprint's component template, so every placed copy takes it (propagated, compiled,
// saved), once however many copies are placed; a dry run only lists the moves.
void MovePartsInBlueprints(const TArray<FMcpPartMove>& Moves, bool bDryRun, TMap<FString, FString>& PinnedBlueprints,
                           TArray<TSharedPtr<FJsonValue>>& OutDone, TArray<FString>& OutSkipped);
} // namespace McpCoplanar
