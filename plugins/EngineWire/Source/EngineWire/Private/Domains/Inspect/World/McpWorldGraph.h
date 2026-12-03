// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Navigation/Analytics/McpLevelLayout.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// inspect query_world (world.query): a spatial memory of the level in four layers, after Hydra's 3D scene graph
// (Hughes et al., RSS 2022), kept between calls so a question costs what it touches, not the whole level:
//   1. objects: every actor's box (as control_actor list reads it) in a hash grid, checked against the box each actor's
//      components hold now on each call (an actor added, deleted, moved, re-meshed, or with a child component moved or
//      a spline edited, is caught however it changed) and filed again only when it changed;
//   2. places: the walkable nav mesh sampled into points with their walkable neighbours (McpLevelLayout::Sample);
//   3. rooms: those points split into rooms and corridors at narrow doorways, with the doors (McpLevelLayout::Spaces);
//   4. buildings: rooms under a roof joined through their doors into buildings; the open-air spaces joined likewise
//      into outdoor areas.
// Layers 2 to 4 are built on the first question that needs them (kept when the level has none) and rebuilt when the
// nav mesh changes (its tiles' fingerprint) or an object that shapes them (ShapesSpaces) is added, moved or removed
// where they were sampled; each answer says how old they are.
namespace McpWorldGraph
{
/** Whether Actor is part of what the room layers are built from: a primitive that is not Movable (the game does not move
 *  it) and affects navigation (a floor or a wall) or blocks visibility traces (a roof over a room). */
bool ShapesSpaces(const AActor& Actor);

struct FObject
{
    TWeakObjectPtr<AActor> Actor;
    FBox Box = FBox(ForceInit);
    bool bShapesSpaces = false; // a wall, floor or roof of the room layers (ShapesSpaces), when Box was read
    int32 Space = INDEX_NONE; // room or corridor (index into the layout's spaces); -1 off the walkable map
    bool bPlaced = false;     // Space is current
    bool bLive = false;       // the slot holds an actor (freed slots are reused)
};

struct FArea
{
    bool bCovered = false;   // a building (rooms under a roof) or an outdoor area
    TArray<int32> Spaces;
    FBox Bounds = FBox(ForceInit);
};

struct FStats
{
    int32 Added = 0, Moved = 0, Removed = 0;
    double SweepMs = 0.0;
    double SpacesBuildMs = 0.0;
    double SpacesAgeSeconds = -1.0; // -1: not built
};

class FGraph
{
public:
    /** The graph of World, built and brought up to date (bSweep false: as last swept, built if new). */
    static FGraph& For(UWorld* World, bool bSweep = true);
    /** The graph of World swept at most once a frame while no actor is modified, added or deleted: for a call that asks
     *  about each of thousands of actors in turn (McpWorldGraphCurrent.cpp). */
    static FGraph& Current(UWorld* World);
    /** Stops following edits and forgets every graph (module shutdown). */
    static void StopFollowing();
    static void ForgetAll();

    /** Bring the object layer up to date with the level: new actors in, gone ones out, moved ones re-read. */
    void Sweep();
    /** Build places, rooms and buildings if missing or stale; false with OutCode and OutMessage when the nav mesh
     *  cannot be read. */
    bool EnsureSpaces(FString& OutCode, FString& OutMessage);

    /** Objects whose boxes come within Radius of Point (any distance when Radius < 0), nearest first, at most Limit. */
    TArray<TPair<int32, double>> Near(const FVector& Point, double Radius, int32 Limit, TFunctionRef<bool(const FObject&)> Keep,
                                      int32* OutFound = nullptr) const;
    /** Objects whose boxes overlap Box. */
    TArray<int32> Within(const FBox& Box, TFunctionRef<bool(const FObject&)> Keep) const;
    /** Objects resting on Index's top (Supported) and the one it rests on (its support), from the boxes. */
    void Contacts(int32 Index, TArray<int32>& OutOnTop, int32& OutSupport, TArray<int32>& OutInside) const;
    /** The space (room or corridor) Index stands in, placing it if needed; INDEX_NONE off the walkable map. */
    int32 SpaceOf(int32 Index);
    int32 SpaceAt(const FVector& Point) const;
    /** The area (building or outdoor area) of a space. */
    int32 AreaOfSpace(int32 Space) const { return AreaOf.IsValidIndex(Space) ? AreaOf[Space] : INDEX_NONE; }
    /** Spaces from one to another through doors, fewest metres walked: the spaces in order and the doors crossed. */
    bool Route(int32 From, int32 To, TArray<int32>& OutSpaces, TArray<int32>& OutDoors, double& OutCm) const;

    int32 FindActor(const AActor* Actor) const;
    /** Whether the spaces would be built again at the next EnsureSpaces: never built, the nav mesh changed, or an object
     *  that shapes them changed where they were sampled. */
    bool SpacesStale() const;

    TArray<FObject> Objects;
    McpLevelLayout::FGraph Places;
    McpLevelLayout::FLayout Layout;
    TArray<int32> AreaOf;
    TArray<FArea> Areas;
    FStats Stats;
    double CellCm = 1000.0;
    bool bSwept = false;
    uint64 SweptFrame = 0;
    uint64 SweptEdits = 0;

private:
    void Insert(int32 Index);
    void Erase(int32 Index);
    void NoteShapeChange(const FObject& Object);
    bool CellRange(const FBox& Box, FIntVector& OutMin, FIntVector& OutMax) const;
    void BuildAreas();
    uint32 NavFingerprint() const;

    TWeakObjectPtr<UWorld> World;
    TMap<TWeakObjectPtr<AActor>, int32> IndexOf;
    TMap<FIntVector, TArray<int32>> Cells;
    TArray<int32> Large;     // boxes spanning too many cells to file; checked on every query
    TArray<int32> FreeSlots;
    TMap<FIntPoint, TArray<int32>> PlaceCells; // place samples by their grid cell
    FBox PlacesArea = FBox(ForceInit);         // the box the places were sampled over (cell 0,0 at its Min)
    uint32 SpacesNav = 0;    // NavFingerprint when the spaces were built
    double SpacesBuiltAt = -1.0; // -1 until built: an empty layout, once built, is kept like any other
    FBox SpacesReach = FBox(ForceInit); // where an object shapes the spaces: the places' box and the roofs above it
    bool bSpacesDirty = false; // an object that shapes the spaces changed within SpacesReach since they were built
};

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket);
}
