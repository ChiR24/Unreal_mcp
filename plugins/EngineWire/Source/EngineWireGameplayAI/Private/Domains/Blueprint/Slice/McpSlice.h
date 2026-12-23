// Copyright (c) 2025 EngineWire Contributors
// Vertical slices (blueprint.compile_vertical_slice, blueprint.audit_vertical_slice): a level of keys, locked doors,
// treasures and goals made into a game that runs. A director Actor Blueprint is written with plain engine nodes: ten
// times a second it takes the player pawn's location and, as this model's Step does, takes a key or treasure the pawn
// touches (hidden, collision off), opens a door the pawn touches holding its key type (spending the key when the door
// consumes it), marks a goal reached, and wins when every goal (and, when asked, every treasure) is reached; a time
// limit loses. Touching is the pawn's location inside the actor's bounds grown by Reach on every side.
// The proof joins two checks. The level: McpLevelLocks::Verify on the same actors (every goal and treasure reachable in
// every order of play, with the player's own movement). The logic: the compiled DirectorStep, called on the placed
// director, is held to Step after every touch, along the level's witness (where the player actually stands to take
// each key and open each door), with doors tried before their keys, and along seeded random orders; every actor and
// the director are then put back.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class UBlueprint;
class UWorld;

namespace McpAnytime {
struct FCall;
}
namespace McpLevelLocks {
struct FVerified;
}

namespace McpSlice {
enum class EKindOf : uint8 { Key, Lock, Goal, Treasure };

struct FEntity {
  AActor *Actor = nullptr;
  FString Name;          // actor label
  int32 Type = INDEX_NONE; // key and lock: index into FSpec::Types
  bool bConsumes = false;  // lock: opening spends one key of its type
};

struct FSpec {
  TArray<FString> Types; // key types, in first-seen order
  TArray<FEntity> Keys, Locks, Goals, Treasures;
  bool bRequireTreasures = false;
  double Reach = 100.0;    // cm round each actor's bounds that counts as touching it
  double TimeLimit = 0.0;  // seconds; 0 none
  FString NextLevel;       // opened 3 s after the win; empty stays
  int32 Num() const { return Keys.Num() + Locks.Num() + Goals.Num() + Treasures.Num(); }
};

struct FState {
  TArray<int32> Held;  // per type
  TArray<bool> Taken, Opened, Reached, Got;
  int32 Score = 0;
  bool bWon = false;
};

// Which actors one location touches, per kind.
struct FTouch {
  TArray<bool> Keys, Locks, Goals, Treasures;
};

// ---- Pure ----
FState Initial(const FSpec &Spec);
// One DirectorStep: keys, then treasures, then doors, then goals, then the win, in index order.
void Step(const FSpec &Spec, const FTouch &Touch, FState &State);
// Whether two states agree; OutWhy names the first difference.
bool Same(const FSpec &Spec, const FState &Want, const FState &Have, FString &OutWhy);
// The spec as the director stores it (names, types, flags), and back; actors are left null by Parse.
FString Store(const FSpec &Spec);
bool Parse(const FString &Text, FSpec &Out, FString &OutWhy);

// ---- Level ----
// Keys, locks and goals as verify_lock_and_key reads them (payload lists and mcp.lock/key/goal tags), treasures from
// treasures[] and mcp.treasure tags, and the director's options; false with OutWhy (OutCode) when an actor is missing
// or the slice has no goal or more than 64 actors.
bool ReadSpec(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy, FString &OutCode);
// Whether At lies inside Actor's bounds grown by Reach (the director's SliceNear).
bool Near(const AActor *Actor, const FVector &At, double Reach);
FTouch TouchAt(const FSpec &Spec, const FVector &At);
// The slot variable that holds an entity on the director: Key0, Lock2, Goal0, Treasure1.
FString Slot(EKindOf Kind, int32 Index);

// ---- Editor ----
TSharedPtr<FJsonObject> Recipe(const FSpec &Spec);
// The proof: level (verify_lock_and_key off the game thread, with Payload's startActor, pawnClass and budgets),
// wiring, conformance, restored. Director may be null (then the first of the class the caller may reach). Done gets it on
// the game thread, in Call's brackets, once the level is checked, or null with why and code: NOT_A_SLICE when the class is
// no slice, CONFLICT when an actor of the slice or the director went while the level was checked.
using FAudited = TFunction<void(const TSharedPtr<FJsonObject> &Proof, const FString &Why, const FString &Code)>;
void AuditLater(const McpAnytime::FCall &Call, UWorld &World, UBlueprint &Blueprint, AActor *Director, const TSharedPtr<FJsonObject> &Payload, FAudited Done);
// ---- The level (McpSliceLevel.cpp) ----
// One move of the level's witness play: what it does (take, open, through, jump, drop), the actor it names, and where
// the pawn stands (its centre) once the move is played.
struct FMove {
  FString Do, Actor;
  FVector At = FVector::ZeroVector;
};
// verify_lock_and_key's ask on the slice's actors (treasures as goals too; Payload's startActor, pawnClass, maxStates,
// budgetMs and maxCells passed on).
TSharedPtr<FJsonObject> LevelAsk(const FSpec &Spec, const TSharedPtr<FJsonObject> &Payload);
// Its answer (McpLevelLocks::VerifyLater) as the level check's summary for the proof: OutVerdict pass (playable), fail,
// or inconclusive (with the reason in the row); OutPlay the witness.
TSharedPtr<FJsonObject> LevelRow(UWorld &World, const TSharedPtr<FJsonObject> &Payload, const McpLevelLocks::FVerified &Checked,
                                 TArray<FMove> &OutPlay, FString &OutVerdict);
// Where the pawn stands touching an actor: its bounds' centre.
FVector CentreOf(const AActor *Actor);

// ---- The placed director (McpSliceDrive.cpp) ----
// Its state read back from its variables, and written (Reset: the initial state, Done off).
FState ReadState(const FSpec &Spec, const AActor &Director);
void WriteState(const FSpec &Spec, const FState &State, AActor &Director);
// One call of the compiled DirectorStep at At; false when the class has none.
bool Drive(AActor &Director, const FVector &At);
// What the director changes on the actors it drives (hidden, collision), to put back.
struct FSnapshot {
  TArray<AActor *> Actors;
  TArray<bool> Hidden, Colliding;
};
FSnapshot Snap(const FSpec &Spec);
void Restore(const FSnapshot &Snapshot);
} // namespace McpSlice
