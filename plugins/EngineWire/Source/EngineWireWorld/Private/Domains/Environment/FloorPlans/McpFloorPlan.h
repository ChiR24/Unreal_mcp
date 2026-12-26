// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
class FJsonObject;
class UStaticMesh;
class UWorld;
class ULevel;

// A building shell from a floor plan (build_environment compile_floor_plan): storeys of rooms as rectangles, openings
// (doors between rooms or out, windows), stairs or ramps joining a room to one on the storey above. The shell is laid
// as boxes of one piece mesh: floor slabs, walls on the room edges (a shared wall built once) cut at each opening,
// ceilings where nothing stands above, a roof with eaves, and the stairs or ramps with their stairwells cut from the
// floor above; then stood in a nav probe world and proved walked from the outer doors to every room on every storey.
namespace McpFloorPlan
{
struct FRect
{
    FVector2D Min = FVector2D::ZeroVector, Max = FVector2D::ZeroVector;
    FVector2D Size() const { return Max - Min; }
    bool IsValid() const { return Max.X - Min.X > 0.5 && Max.Y - Min.Y > 0.5; }
    FRect Grown(double By) const { return {Min - FVector2D(By), Max + FVector2D(By)}; }
    bool Overlaps(const FRect& O) const { return Min.X < O.Max.X - 0.5 && O.Min.X < Max.X - 0.5 && Min.Y < O.Max.Y - 0.5 && O.Min.Y < Max.Y - 0.5; }
    bool Contains(const FRect& O) const { return O.Min.X >= Min.X - 0.5 && O.Min.Y >= Min.Y - 0.5 && O.Max.X <= Max.X + 0.5 && O.Max.Y <= Max.Y + 0.5; }
};

struct FRoom
{
    FString Name;
    int32 Storey = 0;
    FRect Rect;
};

// A door or window: in the wall between two rooms of a storey (B set), or in Room's outer wall on Side (+X, -X, +Y, -Y).
struct FOpening
{
    int32 A = INDEX_NONE, B = INDEX_NONE; // rooms
    int32 Side = INDEX_NONE;              // 0 +X, 1 -X, 2 +Y, 3 -Y for an outer one
    bool bWindow = false;
    double Width = 100.0, Height = 210.0, Sill = 0.0;
    double Along = -1.0;                  // its centre from the start of the wall it may stand in; < 0 the middle
    bool bAgentWidth = false;             // a door given no width: as wide as the level's nav agent passes (at least 100)
    // Where it was put (set by Lay): the wall line, its axis (0 a wall along X, 1 along Y), its span along it.
    int32 Axis = 0;
    double Line = 0.0, Lo = 0.0, Hi = 0.0;
};

// A straight flight of stairs or a ramp from room From up to room To on the storey above.
struct FStair
{
    int32 From = INDEX_NONE, To = INDEX_NONE;
    bool bRamp = false;
    double Width = 120.0, SlopeDeg = 30.0;
    bool bPlaced = false;                 // At and Dir given
    FVector2D At = FVector2D::ZeroVector; // the foot of the flight, centred across it
    int32 Dir = 0;                        // the way up: 0 +X, 1 -X, 2 +Y, 3 -Y
    double Length = 0.0;                  // set by Lay
    bool bAgentWidth = false;             // no width given: as wide as the level's nav agent walks an open flight
};

struct FPlan
{
    FVector Origin = FVector::ZeroVector; // plan coordinates are from here; storey 0's floor is at its Z
    TArray<double> Heights;               // per storey, floor to floor
    TArray<FRoom> Rooms;
    TArray<FOpening> Openings;
    TArray<FStair> Stairs;
    double Thickness = 20.0, RoofThickness = 20.0, Eaves = 30.0;
    bool bRoof = true;
    double StepRise = 18.0, Tread = 30.0; // the steepest step a flight takes, and its depth
    double Passage = 0.0;                 // the narrowest gap the agent walks; > 0 keeps each room joined round its flights
    double Elevation(int32 Storey) const;
};

enum class EKind : uint8 { Floor, Wall, Ceiling, Roof, Stairs };

// One box of the shell, in world cm.
struct FPiece
{
    EKind Kind = EKind::Floor;
    int32 Storey = 0, Room = INDEX_NONE;
    FVector Center = FVector::ZeroVector, Size = FVector::ZeroVector; // axis-aligned, before Pitch
    double PitchDeg = 0.0; // a ramp: turned about the axis across it, up toward Dir
    int32 Dir = 0;
    FString Label;
};

/** The plan a call states; false with why and a code (INVALID_ARGUMENT). */
bool ReadPlan(const TSharedPtr<FJsonObject>& Payload, FPlan& Out, FString& OutWhy, FString& OutCode);
/** Rect less each of Holes, as rectangles that do not overlap. */
TArray<FRect> Subtract(const FRect& Rect, const TArray<FRect>& Holes);
/** The union of Add less the union of Take, as rectangles that do not overlap, each with the index of the Add it lies in. */
TArray<TPair<FRect, int32>> Region(const TArray<FRect>& Add, const TArray<FRect>& Take);
/** Each opening put in its wall (OPENING_DOES_NOT_FIT when no wall of it holds it, the rooms named). */
bool PlaceOpenings(FPlan& Plan, FString& OutWhy);
/** Each stair or ramp placed where none is given: the flight and a landing a flight wide at each end inside both
    rooms, clear of their doors and other flights (STAIRS_DO_NOT_FIT with the length it needs). */
bool PlaceStairs(FPlan& Plan, FString& OutWhy);
/** The walls of every storey: each room edge once, joined at the corners, cut at the openings. */
void LayWalls(const FPlan& Plan, TArray<FPiece>& Out);
/** Floors (stairwells cut out), ceilings where nothing stands above, the roof, and the stairs or ramps. */
void LaySlabs(const FPlan& Plan, TArray<FPiece>& Out);
void LayStairs(const FPlan& Plan, TArray<FPiece>& Out);
/** The boxes that share volume (ramps aside): what would flicker or stand in another; pairs of piece indices. */
TArray<FIntPoint> Overlapping(const TArray<FPiece>& Pieces);
/** A static mesh fitted to a piece's box: its rotation (a flat mesh's flat side across the box's thin side), scale and
    location. */
FTransform FitMesh(const UStaticMesh& Mesh, const FPiece& Piece);

// Laying the shell (McpFloorPlanSolid.cpp): a static mesh actor per box, or with solid the whole shell as one
// watertight mesh, made by Manifold booleans a second way (the boxes with whole walls, less a box per opening) and
// checked against the first: a closed oriented manifold crossing itself nowhere, equal to the union of the cut boxes.
void LayBoxes(UWorld* World, const TArray<FPiece>& Pieces, UStaticMesh& Mesh, const FString& Folder, const FName& Tag, TArray<FString>& OutSpawned);
struct FSolidTarget
{
    bool bApply = false;         // write the asset and spawn the actor; else only build and check
    FString Name, Folder, AssetFolder;
    FName Tag;
};
struct FSolid
{
    bool bOk = false;            // built (Why says what failed when not)
    bool bUnavailable = false;   // this engine build cannot make a solid
    bool bManifold = false, bHolds = false;
    int32 Openings = 0, Genus = 0, Shells = 0, Triangles = 0;
    double Volume = 0.0, BoxVolume = 0.0; // the mesh's, and the cut boxes' summed
    double Extra = 0.0, Missing = 0.0;    // the mesh less the boxes' union, and the union less the mesh
    FString Asset, Actor, Why;
};
FSolid LaySolid(UWorld* World, const FPlan& Plan, const TArray<FPiece>& Pieces, UStaticMesh& Mesh, const FSolidTarget& Target, TArray<FString>& OutSpawned);
TSharedPtr<FJsonObject> SolidJson(const FSolid& Solid);

// The nav proof: each room on each storey walked to from outside the outer doors on the ground storey.
struct FReachProof
{
    TArray<bool> Reached;        // per room
    TArray<int32> Narrow;        // openings narrower than the agent walks through
    FVector Start = FVector::ZeroVector;
    bool bFromDoors = true;      // false: no outer door, walked from the first room
    double AgentRadius = 0.0, BuildSeconds = 0.0;
    int32 Layers = 0, LayerTiles = 0; // the most nav mesh layers the shell stacks in one tile; tile layers in all
    FString Why;                 // set when it could not be asked
};
FReachProof Prove(UWorld* World, const FPlan& Plan, const TArray<FPiece>& Pieces, UStaticMesh& Mesh);

// The level's own navigation made to hold the shell (McpFloorPlanNav.cpp): a NavMeshBoundsVolume round it unless one
// covers it already, the level's nav mesh made if it has none, and each Recast nav mesh set to hold its tile layers.
// With bApply false it only says what the level lacks. Holds when the level's nav mesh then covers and holds the shell.
struct FLevelNav
{
    bool bHolds = false;
    FString Bounds, Why;         // the bounds volume covering the shell (added or found); what the level lacks
    bool bBoundsAdded = false;
    int32 Layers = 0;            // the layers per tile the level's nav mesh needs for the shell
    TArray<TSharedPtr<FJsonValue>> Meshes; // {name, averageLayersPerTile, raisedFrom?, tilePoolSize?}
};
FLevelNav FitLevelNav(UWorld* World, const TArray<FPiece>& Pieces, const FReachProof& Reach, const FString& Name, const FName& Tag, bool bApply);

/** One compile_floor_plan call (McpFloorPlanJob.cpp): read on the game thread, the program laid and the shell planned and
    proved on a worker (the probe world's nav builds in hops back), the shell built and the reply sent on the game thread. */
struct FPlanJob
{
    // As read on the game thread.
    TSharedPtr<FJsonObject> Payload;
    TWeakObjectPtr<UWorld> World;      // read only in hops
    TWeakObjectPtr<ULevel> Level;
    UStaticMesh* Mesh = nullptr; // held by Keep
    double Door = 0.0, Flight = 0.0, Passage = 0.0;
    double Began = 0.0, ReadMs = 0.0, SolvedAt = 0.0;
    int32 Redone = 0;
    /** Made and released on the game thread only. */
    TUniquePtr<TArray<TStrongObjectPtr<UObject>>> Keep;
    McpAnytime::FMeter Meter;
    // As planned on the worker.
    TSharedPtr<FJsonObject> Stated, Layout;
    FPlan Plan;
    TArray<FPiece> Pieces;
    FReachProof Reach;
    double AskedRise = 0.0;
    FString Why, Code;           // set when refused
};
/** The plan and its proof, on a worker. */
void SolvePlan(FPlanJob& Job);
/** The shell built from the job's plan and the reply, on the game thread. */
void CommitPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FPlanJob& Job);
/** Whether CommitPlan's shell is whole, so the one before it may go: every piece Made, or the one solid with its proof. */
bool CompleteSpawn(bool bSolid, bool bHolds, int32 Expected, int32 Made);

bool HandleCompileFloorPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFloorPlan
