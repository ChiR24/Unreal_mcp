// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

namespace McpCoplanar
{
namespace
{
// A mesh kept out of the main view cannot flicker in it: a hidden one, one drawn outside the main pass, and a water body's
// two info meshes, which its own scene proxy hides from every pass but the water info texture's (an ocean was reported as
// one coplanar pair of them). Matched by class name so the plugin needs no link to the Water module.
bool McpCoplanarDrawnInView(const UStaticMeshComponent* Component)
{
    return Component && Component->GetStaticMesh() && Component->IsVisible() && !Component->bHiddenInGame &&
           Component->bRenderInMainPass && Component->GetClass()->GetFName() != TEXT("WaterBodyInfoMeshComponent");
}

constexpr double McpCoplanarSameNormal = 0.99995; // half a degree, as the triangles of one region agree
constexpr int32 McpCoplanarCrowd = 64; // a piece beside more than this is told by its faces: a sky dome's box, or a room's, holds all that stands in it

FTransform PieceTransform(const FMcpCoplanarPiece& Piece)
{
    FTransform Transform = Piece.Component->GetComponentTransform();
    if (Piece.Instance != INDEX_NONE)
    {
        CastChecked<UInstancedStaticMeshComponent>(Piece.Component)->GetInstanceTransform(Piece.Instance, Transform, true);
    }
    return Transform;
}

// Reads each piece's faces where another piece stands within Reach. A rounded cube has some two hundred flat faces, of
// which only those along a joint reach the next cube: a wall of thousands was read, kept and compared whole.
void ReadFacesBesideOthers(TArray<FMcpCoplanarPiece>& Pieces, double Reach, bool bUnnamedToo, FMcpCoplanarLimit* Limit)
{
    FMcpRegionCache Regions;
    TArray<TArray<int32>> Beside;
    Beside.SetNum(Pieces.Num());
    ForNeighbours(Pieces, Reach, Limit, [&](int32 A, int32 B)
    {
        if (bUnnamedToo || Pieces[A].bNamed || Pieces[B].bNamed)
        {
            Beside[A].Add(B);
            Beside[B].Add(A);
        }
    });
    TMap<int32, TArray<FBox>> Crowded; // the boxes of such a piece's faces
    TArray<FBox> Near;
    for (int32 At = 0; At < Pieces.Num() && !FMcpCoplanarLimit::IsOver(Limit); ++At)
    {
        FMcpCoplanarPiece& Piece = Pieces[At];
        const FBox Own = Piece.Bounds.ExpandBy(Reach);
        Near.Reset();
        for (const int32 Other : Beside[At])
        {
            const FMcpCoplanarPiece& There = Pieces[Other];
            if (Beside[Other].Num() <= McpCoplanarCrowd || There.Component->IsA<USplineMeshComponent>())
            {
                Near.Add(There.Bounds.ExpandBy(Reach));
                continue;
            }
            TArray<FBox>* Boxes = Crowded.Find(Other);
            if (!Boxes)
            {
                Boxes = &Crowded.Add(Other);
                const FTransform Transform = PieceTransform(There);
                for (const McpPlanar::FRegion& Region : MeshRegions(There.Component->GetStaticMesh(), Regions))
                {
                    Boxes->Add(RegionBox(Region, Transform).ExpandBy(Reach));
                }
            }
            Near.Append(Boxes->FilterByPredicate([&Own](const FBox& Box) { return Box.Intersect(Own); }));
        }
        if (Near.IsEmpty())
        {
            continue;
        }
        if (const USplineMeshComponent* Spline = Cast<USplineMeshComponent>(Piece.Component))
        {
            AddSplineFaces(Spline, Regions, Piece);
        }
        else
        {
            AddRegionFaces(MeshRegions(Piece.Component->GetStaticMesh(), Regions), PieceTransform(Piece), Piece, &Near);
        }
    }
}
} // namespace

bool FacesInOnePlane(const FMcpCoplanarFace& A, const FMcpCoplanarFace& B, FMcpCoplanarMeet& Out, const FVector& Shift)
{
    if (FVector::DotProduct(A.Normal, B.Normal) < McpCoplanarSameNormal)
    {
        return false;
    }
    const FVector Delta = B.Center + Shift - A.Center;
    Out.Gap = FMath::Abs(FVector::DotProduct(Delta, A.Normal));
    if (Out.Gap > McpCoplanarPlaneTolerance)
    {
        return false;
    }
    // The rectangles first, cheaply: B's reach along A's axes (exact when they share axes, a bound when B is turned).
    const double ReachU = FMath::Abs(FVector::DotProduct(B.U, A.U)) * B.HalfU + FMath::Abs(FVector::DotProduct(B.V, A.U)) * B.HalfV;
    const double ReachV = FMath::Abs(FVector::DotProduct(B.U, A.V)) * B.HalfU + FMath::Abs(FVector::DotProduct(B.V, A.V)) * B.HalfV;
    const double CenterU = FVector::DotProduct(Delta, A.U);
    const double CenterV = FVector::DotProduct(Delta, A.V);
    if (FMath::Min(A.HalfU, CenterU + ReachU) - FMath::Max(-A.HalfU, CenterU - ReachU) <= McpCoplanarMinOverlap ||
        FMath::Min(A.HalfV, CenterV + ReachV) - FMath::Max(-A.HalfV, CenterV - ReachV) <= McpCoplanarMinOverlap)
    {
        return false;
    }
    // Then what both draw: B's triangles in A's frame, clipped against A's.
    const FVector2D BU(FVector::DotProduct(B.U, A.U), FVector::DotProduct(B.U, A.V));
    const FVector2D BV(FVector::DotProduct(B.V, A.U), FVector::DotProduct(B.V, A.V));
    TArray<FVector2D> Theirs;
    Theirs.Reserve(B.Corners.Num());
    for (const FVector2D& Corner : B.Corners)
    {
        Theirs.Add(FVector2D(CenterU, CenterV) + BU * Corner.X + BV * Corner.Y);
    }
    const McpPlanar::FOverlap Shared = McpPlanar::Overlap(A.Corners, Theirs);
    if (Shared.Area <= 0.0)
    {
        return false;
    }
    Out.Area = Shared.Area;
    Out.U = Shared.Box.GetSize().X;
    Out.V = Shared.Box.GetSize().Y;
    Out.Center = A.Center + A.U * Shared.Box.GetCenter().X + A.V * Shared.Box.GetCenter().Y;
    return Out.U > McpCoplanarMinOverlap && Out.V > McpCoplanarMinOverlap && Out.Area > McpCoplanarMinOverlap * McpCoplanarMinOverlap;
}

TArray<FMcpCoplanarPiece> CollectPieces(UWorld* World, const FString& NameFilter, const TArray<AActor*>* Focus,
                                        FString* OutNote, FMcpCoplanarLimit* Limit, double Moves)
{
    TArray<FMcpCoplanarPiece> Pieces;
    // With a focus only pieces that can meet a mesh of a focus actor are read.
    // Its meshes, not its whole box: a character's trail reached from where it had stood to where a call put it, and
    // every piece of the level in between was read and compared (two minutes in a level of 30,000 instances).
    TArray<FBox> Near;
    if (Focus)
    {
        for (const AActor* Actor : *Focus)
        {
            TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
            for (const UStaticMeshComponent* Mesh : Meshes)
            {
                if (McpCoplanarDrawnInView(Mesh))
                {
                    Near.Add(Mesh->Bounds.GetBox().ExpandBy(McpCoplanarPlaneTolerance + 1.0));
                }
            }
        }
        if (Near.IsEmpty())
        {
            return Pieces;
        }
    }
    auto IsNear = [Focus, &Near](const FBox& Bounds)
    { return !Focus || Near.ContainsByPredicate([&Bounds](const FBox& Box) { return Box.Intersect(Bounds); }); };
    // The focus first: what a call has just placed stands last in the level, and would be what a limit leaves unread.
    TArray<AActor*> Actors = Focus ? *Focus : TArray<AActor*>();
    const int32 Named = Actors.Num();
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (!Focus || !Focus->Contains(*It))
        {
            Actors.Add(*It);
        }
    }
    int32 Owner = 0;
    int32 InstancesLeft = 0;
    for (int32 At = 0; At < Actors.Num() && !FMcpCoplanarLimit::IsOver(Limit); ++At)
    {
        AActor* Actor = Actors[At];
        // A path-restricted caller is shown only actors in levels inside its prefixes, here as in every listing.
        if (!Actor || Actor->IsHidden() || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
        {
            continue;
        }
        ++Owner;
        const bool bNamed = Focus ? At < Named : McpActorNameContains(Actor, NameFilter);
        TArray<UStaticMeshComponent*> Components;
        Actor->GetComponents<UStaticMeshComponent>(Components);
        for (const UStaticMeshComponent* Component : Components)
        {
            if (!McpCoplanarDrawnInView(Component) || !IsNear(Component->Bounds.GetBox()) || FMcpCoplanarLimit::IsOver(Limit))
            {
                continue;
            }
            const UStaticMesh* Mesh = Component->GetStaticMesh();
            auto NewPiece = [&](const FBox& Bounds) -> FMcpCoplanarPiece&
            {
                FMcpCoplanarPiece& Piece = Pieces.AddDefaulted_GetRef();
                Piece.Actor = Actor;
                Piece.Component = Component;
                Piece.Owner = Owner;
                Piece.Bounds = Bounds;
                Piece.Volume = Bounds.GetVolume();
                Piece.bNamed = bNamed;
                return Piece;
            };
            // Each instance of an instanced mesh is a piece of its own, moved on its own (as PCG and kits place tiles).
            if (const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Component))
            {
                const int32 Count = Instanced->GetInstanceCount();
                if (Count > McpCoplanarMaxInstances)
                {
                    InstancesLeft += Count;
                    continue;
                }
                for (int32 Instance = 0; Instance < Count && !FMcpCoplanarLimit::IsOver(Limit); ++Instance)
                {
                    FTransform Transform;
                    if (!Instanced->GetInstanceTransform(Instance, Transform, true) ||
                        !IsNear(Mesh->GetBoundingBox().TransformBy(Transform)))
                    {
                        continue;
                    }
                    FMcpCoplanarPiece& Piece = NewPiece(Mesh->GetBoundingBox().TransformBy(Transform));
                    Piece.Owner = -(++Owner); // apart from its actor, so moving it moves nothing else
                    Piece.Instance = Instance;
                }
                continue;
            }
            NewPiece(Component->Bounds.GetBox());
        }
    }
    ReadFacesBesideOthers(Pieces, McpCoplanarPlaneTolerance + Moves, Moves > 0.0, Limit);
    // One beside nothing, or with no flat region of any size there (or no CPU copy to read), cannot z-fight.
    Pieces.RemoveAll([](const FMcpCoplanarPiece& Piece) { return Piece.Faces.Num() == 0; });
    for (int32 First = 0, End = 0; First < Pieces.Num(); First = End)
    {
        while (End < Pieces.Num() && Pieces[End].Actor == Pieces[First].Actor)
        {
            ++End;
        }
        for (int32 Part = First; Part < End; ++Part)
        {
            if (Pieces[Part].Instance != INDEX_NONE)
            {
                continue; // carries nothing, and an actor can have tens of thousands
            }
            for (int32 Other = First; Other < End; ++Other)
            {
                if (Other != Part && Pieces[Other].Instance == INDEX_NONE &&
                    Pieces[Other].Component->IsAttachedTo(Pieces[Part].Component))
                {
                    Pieces[Part].Carried.Add(Other);
                }
            }
        }
    }
    if (OutNote && InstancesLeft > 0)
    {
        *OutNote = FString::Printf(TEXT("%d instances of instanced meshes with more than %d instances each (foliage, scattered "
                                        "props) were not checked for coplanar faces."), InstancesLeft, McpCoplanarMaxInstances);
    }
    return Pieces;
}

} // namespace McpCoplanar
