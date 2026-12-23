// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Foundation/Solvers/Anytime/McpAnytime.h"
#include "Foundation/Solvers/LockKey/McpLockKey.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// manage_ai verify_lock_and_key: whether the player can finish a level of locked doors and keys in every order
// they might play it. The level is read with the player's own movement (prove_reachable's graph: walks, steps, falls
// and jumps over the level's collision), so a closed door's collision splits the floor into rooms, a drop is one-way
// and a door one can jump over is found. Rooms are the walk groups, passages the falls and jumps between them, and each
// lock joins the groups the player stands in on either side of it. McpLockKey then searches every state (room, locks
// opened, keys taken, goals reached) for the shortest play that reaches every goal and for a soft-lock. Reads only.
namespace McpLevelLocks
{
struct FLockSpec
{
    const AActor* Actor = nullptr;
    FString Name;
    FString Key; // the key type it takes
    bool bConsumesKey = false;
    FVector Location = FVector::ZeroVector, Bottom = FVector::ZeroVector, Top = FVector::ZeroVector; // as read (ReadSpec)
};

struct FKeySpec
{
    const AActor* Actor = nullptr;
    FString Name;
    FString Key;
    FVector Location = FVector::ZeroVector, Bottom = FVector::ZeroVector, Top = FVector::ZeroVector; // as read (ReadSpec)
};

struct FGoalSpec
{
    const AActor* Actor = nullptr;
    FString Name;
    FVector Location = FVector::ZeroVector, Bottom = FVector::ZeroVector, Top = FVector::ZeroVector; // as read (ReadSpec)
};

struct FSpec
{
    TArray<FLockSpec> Locks;
    TArray<FKeySpec> Keys;
    TArray<FGoalSpec> Goals;
};

/** Locks, keys and goals from the payload's locks[], keys[] and goals[] and from actor tags (mcp.lock:<key>,
 *  mcp.lock:<key>:consumes, mcp.key:<key>, mcp.goal); false with OutError for a name that is no actor in World or an
 *  entry without its key type. */
ENGINEWIRE_API bool ReadSpec(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& OutError);

enum class ESide : uint8
{
    Door,      // stands between two rooms
    Bypassed,  // the floor runs on past it, or a fall or jump gets around it
    Nowhere,   // the player stands nowhere next to it
};

struct FDoor
{
    ESide Side = ESide::Nowhere;
    int32 A = INDEX_NONE; // rooms, the larger side first
    int32 B = INDEX_NONE;
    int32 Sides = 0;      // rooms that touch it; past 2, the two with the most floor beside it are taken
};

/** What of Lock blocks the player: the bounds of its parts that block pawns (empty when none does). */
ENGINEWIRE_API FBox BlockingBox(const AActor* Lock);

/** Each lock's sides in Graph: the rooms (walk groups) with feet within Reach cm of its box, no higher above its
 *  bottom than Rise (the player's feet beside it, not on top of it). */
ENGINEWIRE_API TArray<FDoor> DoorSides(const McpReach::FGraph& Graph, const TArray<FBox>& Boxes, double Reach, double Rise);

/** The lock-and-key problem Graph and Doors pose: rooms are Graph's groups plus one room off the graph (OffGraph) for a
 *  key or goal the player stands nowhere near, which nothing reaches. OutLockOf maps the problem's locks to Doors. */
ENGINEWIRE_API McpLockKey::FProblem Pose(const McpReach::FGraph& Graph, const TArray<FDoor>& Doors, const TArray<int32>& DoorKeys,
                          const TArray<bool>& DoorConsumes, TArray<int32>& OutLockOf);

/** Marks a Door whose sides the passages join without it Bypassed. */
void MarkBypassed(const McpLockKey::FProblem& Problem, const TArray<int32>& LockOf, TArray<FDoor>& Doors);

/** The reply's rows (locks, keys, goals, the rooms they stand in, the witness and the soft-lock, each step in words)
 *  into Result; returns the message: the verdict and why. Types names each key type the problem numbers. */
FString WriteReply(const FSpec& Spec, const TArray<FDoor>& Doors, const TArray<int32>& LockOf, const McpLockKey::FProblem& Problem,
                   const McpLockKey::FResult& Solved, const McpReach::FGraph& Graph, const TArray<FString>& Types,
                   const FString& StartName, bool bClipped, const TSharedPtr<FJsonObject>& Result);

/** What the check reads from the level, on the game thread (ReadVerify); the rest of it (SolveVerify) reads the level
 *  only by queries, so it may run on a worker. */
struct FVerifyRead
{
    FSpec Spec;
    McpReach::FMover Mover;
    FString PawnName, StartName;
    FVector Start = FVector::ZeroVector;
    FBox Bounds = FBox(ForceInit);
    double Margin = 0.0;
    TArray<const AActor*> Ignore;
    TArray<FBox> Boxes; // per lock: what of it blocks the player
    TArray<int32> DoorKeys;
    TArray<bool> DoorConsumes;
    TArray<FString> Types;
    int32 MaxCells = 0, MaxStates = 0;
    double BudgetSeconds = 8.0;
};

/** The check's reading of World and Payload (game thread): false with OutMessage and OutCode when it is refused (no pawn
 *  class, an actor named that is not there). */
ENGINEWIRE_API bool ReadVerify(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FVerifyRead& Out, FString& OutMessage, FString& OutCode);

/** The check on what ReadVerify read, from Began within its budget (any thread; Watch, watching the area, holds the
 *  queries off the game thread): false with OutMessage and OutCode when refused (nothing to stand on at the start). */
ENGINEWIRE_API bool SolveVerify(UWorld* World, FVerifyRead& Read, double Began, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage,
                                FString& OutCode, McpAnytime::FWorldWatch* Watch = nullptr);

/** A check made off the game thread (VerifyLater): its answer, Result and Message, or Code and Message when refused,
 *  with its timing (also in Result when it holds). */
struct FVerified
{
    bool bOk = false;
    TSharedPtr<FJsonObject> Result, Timing;
    FString Message, Code;
    int32 Redone = 0;
    double ReadMs = 0.0;
};

/** The check as the action reads it from Payload, read on the game thread now and solved on a worker under a watch on
 *  the area it takes; Done gets the answer on the game thread, in Call's own brackets (McpAnytime::Launch). When the area
 *  changes meanwhile it is read and solved again (Redone counts), and refused with CONFLICT the third time. */
ENGINEWIRE_API void VerifyLater(const McpAnytime::FCall& Call, const TSharedPtr<FJsonObject>& Payload, TFunction<void(FVerified&)> Done, int32 Redone = 0);

/** manage_ai's handler table form. */
bool HandleVerifyLockAndKey(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLevelLocks
