// Copyright (c) 2025 EngineWire Contributors
//
// The object layer of the world graph (McpWorldGraph.h): actor boxes filed in a hash grid of CellCm cells, kept in
// step with the level by a sweep at each call that compares the box every actor's components hold now (their cached
// bounds, as cheap to read as a transform) with what was filed, so only the actors whose box changed are filed again,
// whatever changed it.

#include "Domains/Inspect/World/McpWorldGraph.h"

#include "Domains/ControlActor/List/McpActorBox.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "ActorEditorUtils.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Info.h"
#include "HAL/PlatformTime.h"

namespace McpWorldGraph
{
namespace
{
constexpr int32 MaxCellsPerObject = 64; // a box over more cells (a landscape, a sky sphere) is checked on every query

TMap<TWeakObjectPtr<UWorld>, TUniquePtr<FGraph>>& Graphs()
{
    static TMap<TWeakObjectPtr<UWorld>, TUniquePtr<FGraph>> Map;
    return Map;
}

// An actor with a place in the level: not a world manager (settings, data layers, nav data, subsystem visualizers,
// the default physics volume: info or unplaceable actors, all filed at the origin), not transient, not the builder brush.
bool HasPlace(const AActor& Actor)
{
    return Actor.GetRootComponent() && !Actor.IsA<AInfo>() && !Actor.HasAnyFlags(RF_Transient) &&
        !Actor.GetClass()->HasAnyClassFlags(CLASS_NotPlaceable) && !FActorEditorUtils::IsABuilderBrush(&Actor);
}

// Boxes this close are the same: bounds recomputed for an unchanged actor round the same way.
constexpr double SameBoxCm = 1.e-3;
}

bool ShapesSpaces(const AActor& Actor)
{
    bool bShapes = false;
    Actor.ForEachComponent<UPrimitiveComponent>(false, [&bShapes](const UPrimitiveComponent* Primitive)
    {
        bShapes |= Primitive->IsRegistered() && Primitive->Mobility != EComponentMobility::Movable &&
            (Primitive->CanEverAffectNavigation() ||
             (Primitive->IsCollisionEnabled() && Primitive->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block));
    });
    return bShapes;
}

void FGraph::NoteShapeChange(const FObject& Object)
{
    // Before the spaces are built there is nothing to make stale.
    bSpacesDirty |= SpacesBuiltAt >= 0.0 && Object.bShapesSpaces && SpacesReach.IsValid && Object.Box.Intersect(SpacesReach);
}

FGraph& FGraph::For(UWorld* InWorld, bool bSweep)
{
    TMap<TWeakObjectPtr<UWorld>, TUniquePtr<FGraph>>& Map = Graphs();
    for (auto It = Map.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid())
        {
            It.RemoveCurrent();
        }
    }
    TUniquePtr<FGraph>& Slot = Map.FindOrAdd(InWorld);
    if (!Slot.IsValid())
    {
        Slot = MakeUnique<FGraph>();
        Slot->World = InWorld;
    }
    if (bSweep || !Slot->bSwept)
    {
        Slot->Sweep();
        Slot->bSwept = true;
    }
    return *Slot;
}

void FGraph::ForgetAll()
{
    Graphs().Reset();
}

bool FGraph::CellRange(const FBox& Box, FIntVector& OutMin, FIntVector& OutMax) const
{
    auto Cell = [this](const FVector& P)
    {
        return FIntVector(FMath::FloorToInt(P.X / CellCm), FMath::FloorToInt(P.Y / CellCm), FMath::FloorToInt(P.Z / CellCm));
    };
    OutMin = Cell(Box.Min);
    OutMax = Cell(Box.Max);
    const int64 Count = int64(OutMax.X - OutMin.X + 1) * (OutMax.Y - OutMin.Y + 1) * (OutMax.Z - OutMin.Z + 1);
    return Count <= MaxCellsPerObject;
}

void FGraph::Insert(int32 Index)
{
    FIntVector Min, Max;
    if (!CellRange(Objects[Index].Box, Min, Max))
    {
        Large.Add(Index);
        return;
    }
    for (int32 X = Min.X; X <= Max.X; ++X)
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
            for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
            {
                Cells.FindOrAdd(FIntVector(X, Y, Z)).Add(Index);
            }
}

void FGraph::Erase(int32 Index)
{
    FIntVector Min, Max;
    if (!CellRange(Objects[Index].Box, Min, Max))
    {
        Large.RemoveSingleSwap(Index);
        return;
    }
    for (int32 X = Min.X; X <= Max.X; ++X)
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
            for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
            {
                if (TArray<int32>* Bucket = Cells.Find(FIntVector(X, Y, Z)))
                {
                    Bucket->RemoveSingleSwap(Index);
                    if (Bucket->IsEmpty())
                    {
                        Cells.Remove(FIntVector(X, Y, Z));
                    }
                }
            }
}

void FGraph::Sweep()
{
    UWorld* W = World.Get();
    if (!W)
    {
        return;
    }
    const double Start = FPlatformTime::Seconds();
    Stats.Added = Stats.Moved = Stats.Removed = 0;
    TBitArray<> Seen(false, Objects.Num());
    for (TActorIterator<AActor> It(W); It; ++It)
    {
        AActor* Actor = *It;
        if (!IsValid(Actor) || !HasPlace(*Actor))
        {
            continue;
        }
        const FBox Box = McpListedActorBox(Actor);
        if (const int32* Found = IndexOf.Find(Actor))
        {
            Seen[*Found] = true;
            FObject& Object = Objects[*Found];
            if (Object.Box.Equals(Box, SameBoxCm))
            {
                continue;
            }
            NoteShapeChange(Object); // where it was
            Erase(*Found);
            Object.Box = Box;
            Object.bShapesSpaces = ShapesSpaces(*Actor);
            Object.bPlaced = false;
            Insert(*Found);
            NoteShapeChange(Object); // where it is
            ++Stats.Moved;
            continue;
        }
        const int32 Index = FreeSlots.Num() ? FreeSlots.Pop() : Objects.AddDefaulted();
        FObject& Object = Objects[Index];
        Object = FObject();
        Object.Actor = Actor;
        Object.bLive = true;
        Object.Box = Box;
        Object.bShapesSpaces = ShapesSpaces(*Actor);
        IndexOf.Add(Actor, Index);
        Insert(Index);
        NoteShapeChange(Object);
        if (Index >= Seen.Num())
        {
            Seen.Add(false, Index + 1 - Seen.Num());
        }
        Seen[Index] = true;
        ++Stats.Added;
    }
    for (int32 Index = 0; Index < Objects.Num(); ++Index)
    {
        if (!Seen[Index] && Objects[Index].bLive)
        {
            NoteShapeChange(Objects[Index]);
            Erase(Index);
            IndexOf.Remove(Objects[Index].Actor);
            Objects[Index] = FObject();
            FreeSlots.Add(Index);
            ++Stats.Removed;
        }
    }
    Stats.SweepMs = (FPlatformTime::Seconds() - Start) * 1000.0;
}

int32 FGraph::FindActor(const AActor* Actor) const
{
    const int32* Found = IndexOf.Find(const_cast<AActor*>(Actor));
    return Found ? *Found : INDEX_NONE;
}
}
