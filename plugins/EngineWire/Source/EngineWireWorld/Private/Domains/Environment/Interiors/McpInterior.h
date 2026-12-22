// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Navigation/McpNavProbe.h"
#include "Foundation/Solvers/McpBoxSat.h"

class AActor;
class FJsonObject;
class FJsonValue;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UStaticMesh;
class UWorld;

namespace McpInterior
{
struct FBriefCheck; // McpInteriorBrief.h
}

// Furnished rooms: build_environment compile_interior and audit_interior. A room is a box with doors in its walls; the
// pieces stand on its floor or on each other. The layout is a constraint layout engine (after Holodeck, CVPR
// 2024, and Infinigen Indoors, CVPR 2024): the caller sends relations (against a wall, in a corner, facing, near, on,
// reachable) and the engine solves the places. OR-Tools CP-SAT places the floor pieces (McpInteriorModel.cpp): no two
// share floor, no door's clearance is covered, a walkway deep clear in front of each, each relation held, the soft goals
// minimised; then Unreal's own nav mesh, built for a person a walkway wide in a world of its own, says which pieces a
// person walking in at a door cannot reach, and those poses are cut and the model solved again (McpInteriorLoop.cpp).
// What stands on another is annealed onto it (McpArrange). When no layout exists, the rules that conflict are named.
// The proof is audit_interior, which reads what stands and judges it on a grid and on the nav mesh.
namespace McpInterior
{
struct FDoor
{
    FVector2D Center = FVector2D::ZeroVector; // on the wall
    FVector2D Inward = FVector2D(1.0, 0.0);   // the wall's normal, into the room
    double Width = 90.0;
};

struct FRoom
{
    FVector2D Min = FVector2D::ZeroVector;
    FVector2D Max = FVector2D::ZeroVector;
    double FloorZ = 0.0;
    double Height = 300.0;
    TArray<FDoor> Doors;
    double DoorClearCm = 90.0; // kept clear inward of each door: its swing and the step through it
    double WalkwayCm = 60.0;   // the narrowest way a person walks: as asked, widened to what the agent's nav mesh walks
    McpNavProbe::FAgent Agent; // the level's nav agent, at least half the walkway asked in radius
    TArray<FString> Walls;     // roomActor's: the walls standing round its floor that the room was taken inside
    bool bDoorsFromWalls = false; // roomActor's doors, none given: the gaps left in its walls

    McpBoxSat::FFootprint Footprint() const;
    /** The door at Point: put on the nearest wall, facing in. */
    FDoor DoorAt(const FVector2D& Point, double Width) const;
    /** The floor kept clear in front of a door. */
    McpBoxSat::FFootprint DoorZone(const FDoor& Door) const;
    /** Where a person comes in at a door: a walkway deep, as wide as the door and at least a walkway, along the wall
        from the door's middle but kept in the room. A door narrower than a walkway is walked as that wide. */
    McpBoxSat::FFootprint Landing(const FDoor& Door) const;
};

// A piece as it stands: its footprint (its front is its +X) and its bottom and top.
struct FPiece
{
    FString Name;
    McpBoxSat::FFootprint Foot;
    double Bottom = 0.0;
    double Top = 0.0;
    bool bFront = false;    // reached at its front rather than at a side beside it
    bool bObstacle = false; // part of the room (a pillar): it blocks the way but is not judged
};

/** Whether Point lies in the footprint, grown by Grow cm on every side. */
bool Contains(const McpBoxSat::FFootprint& Foot, const FVector2D& Point, double Grow = 0.0);

struct FVerdict
{
    TMap<FString, FIntPoint> Tally; // rule: checked, failed
    TArray<TPair<FString, FString>> Violations;
    double WalkableShare = 0.0; // of the free floor, the share a person reaches from a door
    void Note(const FString& Rule, bool bHolds, const FString& Where);
};

/** audit_interior's rules on pieces in a room (McpInteriorJudge.cpp): inside, overlap, supported and doors. Pure. */
FVerdict Judge(const FRoom& Room, const TArray<FPiece>& Pieces);

// compile_interior's layout (McpInteriorModel.cpp): a CP-SAT model over the floor in whole centimetres.
enum class EPlace : uint8
{
    Any,
    Wall,   // its back against a wall
    Corner, // its back against a wall and a side against another
    Center, // a walkway clear of every wall
};

struct FItem
{
    FString Name;
    FVector2D Half = FVector2D::ZeroVector; // its footprint at no turn: X is its depth (front to back), Y its width
    EPlace Place = EPlace::Any;
    bool bFront = true; // a walkway reaches its front (+X), else any one side
    FString Look;       // what it stands as (its mesh, or the actor moved): two items alike in all else are interchangeable
};

// Where an item stands: its footprint in the world, its quarter turns, and the corner of its box from the room's
// corner in whole centimetres (the solver's own coordinates).
struct FPose
{
    McpBoxSat::FFootprint Foot;
    int32 Turn = 0;
    FIntPoint Corner = FIntPoint::ZeroValue;
};

struct FRelation
{
    int32 Subject = INDEX_NONE;
    int32 Object = INDEX_NONE;
    FString Kind; // near or facing
    double Within = 100.0;
    double Degrees = 45.0; // facing: how far off its front the other's centre may lie (90: anywhere its line ahead meets)
    FString Text;
};

// A rule a layout must break (McpInteriorEntail.cpp): a layout that holds every rule asked and breaks this one shows the
// rules asked do not entail it. A relation (near or facing), or an item's place (wall, corner or center).
struct FBreak
{
    FRelation Relation;
    int32 Item = INDEX_NONE;
    EPlace Place = EPlace::Any;
    bool IsSet() const { return Relation.Subject != INDEX_NONE || Item != INDEX_NONE; }
};

// How a correction (McpInteriorCorrect.cpp) changes a rule: kept as asked, loosened (near: a walkway further; facing:
// the other's centre anywhere its line ahead meets; corner: a wall; a front reached: reached at a side), or dropped.
enum class EChange : uint8
{
    Kept,
    Loosened,
    Dropped,
};

// A no-good the engine found: these items, each within Slack cm of the corner it had at the turn it had, left an item
// unreachable on the nav mesh, so they are not to stand so again together.
struct FCut
{
    TArray<TPair<int32, FPose>> Poses;
    int32 Slack = 0;
};

struct FLayoutSpec
{
    FRoom Room;
    TArray<FItem> Items;
    TArray<FRelation> Relations;
    TArray<McpBoxSat::FFootprint> Obstacles;
    // Floor a person cannot reach from any door, the room and its obstacles alone (from the nav mesh, in whole cm from
    // the room's corner): no piece's walkway may lie on it.
    TArray<FIntRect> Unreached;
    int32 Seed = 1;
    double BudgetSeconds = 10.0;
    TArray<FPose> Hint; // per item, or none: a layout to start the search from (a correction's, layoutHint)
    FBreak Break;       // set: a layout must break this rule too (entailment, McpInteriorEntail.cpp)
};

enum class EOutcome : uint8
{
    Layout,
    Impossible, // proved: Conflict names the rules that cannot all hold
    Timeout,
    Error,
};

struct FLayout
{
    EOutcome Outcome = EOutcome::Error;
    TArray<FPose> Chosen; // per item
    TArray<FString> Conflict;
    bool bMinimal = false;
    bool bOptimal = false;   // the soft goals' optimum was proved
    double Objective = 0.0;  // cm of near gaps and facing offsets left
    int32 WalkCuts = 0;      // layouts the walk cut off before this one
    FString Why;
    double Seconds = 0.0;
};

struct FWalkCut;
/** One pose per item by CP-SAT, the soft goals (near pieces close, facing pieces square on) minimised, the cuts kept;
    on no layout the rules that conflict, shrunk while the budget lasts. Hint: poses to start the search from. Learned:
    the walk's cut-sets, kept from call to call for the same room (each holds in every layout of it), and added to.
    bCost false: the first layout that holds every rule, the soft goals left (as the nav rounds take it). */
FLayout Solve(const FLayoutSpec& Spec, const TArray<FCut>& Cuts = {}, const TArray<FPose>& Hint = {}, TArray<FWalkCut>* Learned = nullptr,
              bool bCost = true);
/** Each piece set facing another (and not at a wall), turned from its quarter turn to point straight at the other's
    centre, when turned it still holds what the layout held (in the room, clear of every piece, obstacle and door, its
    front's floor and the others' clear, near what it is asked near); else left at its quarter turn. */
void Aim(const FLayoutSpec& Spec, TArray<FPose>& Chosen);
/** A rule of the model as the caller reads it: fit, doors, reach(Bed), relation(2) -> "Chair facing Desk". */
FString Describe(const FLayoutSpec& Spec, const FString& Rule);
/** The point a person stands at to use an item at Pose: half a walkway in front of its front face. */
FVector2D FrontSpot(const FLayoutSpec& Spec, const FPose& Pose);

// An item as compile_interior was asked for it, and where it ends.
struct FAsked
{
    FString Name;
    UStaticMesh* Mesh = nullptr;
    AActor* Actor = nullptr;     // an actor already in the level, moved
    FVector Scale = FVector::OneVector;
    FBox Local = FBox(ForceInit); // what it draws in its own turned frame, about its pivot
    FString On;                   // the item it stands on
    int32 Floor = INDEX_NONE;     // its index among the floor items
    FVector Location = FVector::ZeroVector;
    double Yaw = 0.0;             // degrees
};

// The engine in the loop (McpInteriorLoop.cpp): what a round of nav mesh checks found.
struct FNavCheck
{
    TArray<bool> Reached;           // per floor item with access (true for one without)
    TArray<FString> Reasons;        // why not, per item
    TArray<int32> ReachedByRound;
    int32 Rounds = 0;
    double AgentRadius = 0.0;
    TArray<int32> NarrowDoors;      // doors narrower than the gap the agent walks through, cut that wide in the probe
    double BuildSeconds = 0.0;
    double WalkableShare = 0.0; // of the free floor, the share on the nav mesh a door reaches
    FString Why; // why the nav mesh could not answer
};

/** Where an item's actor stands for its footprint to be at Pose on a floor at FloorZ. */
FVector LocationAt(const FAsked& Asked, const FPose& Pose, double FloorZ);
/** Solve, then build what was laid in a probe world and walk to every piece from the doors on its nav mesh, cutting
    what is cut off and solving again for at most Rounds rounds; the layout reaching the most pieces is kept. */
FLayout SolveInEngine(const FLayoutSpec& Spec, const TArray<FAsked>& Asked, const TArray<AActor*>& Obstacles, int32 Rounds, FNavCheck& OutCheck);
/** For a room no layout holds on the level's nav cells: the coarsest finer cell (cm) on whose nav mesh the agent's
    walkway narrows enough for one to hold (OutWalkwayCm, that walkway), or 0 when none does. The rules alone are solved,
    without the nav rounds, so the room is laid and walked once the level's nav mesh is built on that cell; each solve
    within Spec's budget and before Ends (FPlatformTime), a cell not decided by then not taken. */
double CellThatHolds(const FLayoutSpec& Spec, double AskedWalkwayCm, double Ends, double& OutWalkwayCm);
/** compile_interior navCells "fit": the level's nav mesh set to CellCm cells in an undo step of its own, and Spec's agent
    and walkway (AskedWalkwayCm, no narrower than that mesh walks) read back from it; false with the reason. */
bool FitCells(UWorld* World, FLayoutSpec& Spec, double CellCm, double AskedWalkwayCm, FString& OutWhy);
/** The nav mesh's verdict on pieces as they stand in the level: per piece, whether a person reaches it from a door. */
FNavCheck NavReach(const FRoom& Room, const TArray<AActor*>& Actors, const TArray<AActor*>& Obstacles, const TSet<AActor*>& FrontAccess);

/** A correction of a room no layout holds: the rules it loosens or drops (minimal: keeping any one of them as asked
    leaves no layout), their cost, the room asked so, and its layout as the nav mesh walked it. */
struct FCorrection
{
    TMap<FString, EChange> Changes;
    TArray<FString> Said; // each change as the caller reads it
    TArray<FString> Relations; // per relation of the room: as the correction asks it, empty when dropped
    int32 Cost = 0;
    bool bCheapest = false; // proved the cheapest of those not found before it
    bool bMinimal = false;  // proved minimal: keeping any one of its rules stricter leaves no layout
    FLayoutSpec Spec;
    FLayout Layout;
    FNavCheck Nav;
};
/** The cheapest minimal corrections in cost order (minimal correction sets, as MARCO, Liffiton et al. 2016, enumerates
    them, each the cheapest hitting set of the room's unsatisfiable cores by implicit hitting sets, MaxHS), at most Count,
    each laid and walked on the nav mesh (SolveInEngine) and kept only when every piece is reached, within Seconds. */
TArray<FCorrection> Correct(const FLayoutSpec& Spec, const TArray<FAsked>& Asked, const TArray<AActor*>& Obstacles, int32 Rounds, int32 Count, double Seconds,
                            TArray<FString>* OutTried = nullptr);
/** Spec with Changes made: the room the caller would ask for (OutRelations: each relation's text so, empty if dropped;
    OutKept: the index asked of each relation kept). */
FLayoutSpec Corrected(const FLayoutSpec& Spec, const TMap<FString, EChange>& Changes, TArray<FString>* OutRelations = nullptr, TArray<int32>* OutKept = nullptr);
/** compile_interior's navmesh reply: the nav mesh rounds and what they reached (FittedFromCell > 0: navCells fit). */
TSharedPtr<FJsonObject> NavReply(const FNavCheck& Nav, const FLayoutSpec& Spec, double FittedFromCell);
/** compile_interior's corrections reply (McpInteriorCorrectReply.cpp) into Result: corrections, each with the call (Payload
    so changed) that lays it, and correctionsTried. */
void CorrectionsReply(FJsonObject& Result, const TArray<FCorrection>& Found, const TArray<FString>& Tried, const TArray<FAsked>& Asked, const TSharedPtr<FJsonObject>& Payload);
/** What a change does to a rule, as the caller reads it. */
FString DescribeChange(const FLayoutSpec& Spec, const FString& Rule, EChange Change);


/** compile_interior's items read (McpInteriorItems.cpp): each a mesh sized as asked or an actor in the level; the floor ones
    also as layout items, and layoutHint (a pose {name, turn, corner} per floor item, its corner inside Room) as Hint.
    False with the refusal. */
bool ReadItems(UWorld* World, const TSharedPtr<FJsonObject>& Payload, const FRoom& Room, TArray<FAsked>& Out, TArray<FItem>& Floor, TArray<FPose>& Hint, FString& Why);

/** The room asked (room {min, max} or roomActor, doors, walkwayCm, doorClearanceCm); false with the refusal. */
bool ReadRoom(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FRoom& Out, FString& OutWhy);
/** An actor as a piece: what it draws, turned with it. */
FPiece PieceOf(const AActor& Actor);
/** audit_interior on actors in the room, relations judged as expect judges them, and Brief's rules on what stands. */
TSharedPtr<FJsonObject> Audit(UWorld* World, const FRoom& Room, const TArray<AActor*>& Actors, const TArray<AActor*>& Obstacles,
                              const TArray<FString>& Relations, const TSet<AActor*>& FrontAccess, TArray<FBriefCheck>* Brief = nullptr);

bool HandleAuditInterior(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileInterior(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpInterior
