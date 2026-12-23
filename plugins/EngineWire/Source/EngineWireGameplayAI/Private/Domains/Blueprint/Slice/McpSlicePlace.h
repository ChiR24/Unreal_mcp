// Copyright (c) 2025 EngineWire Contributors
// compile_vertical_slice's place (the E1 constraint layout for a slice): the keys, treasures and goals named are put
// by CP-SAT where the player stands in the level, as the relations given ask (near an actor, at least so far from one,
// inside one, against a wall, as far from the start as can be, facing one), spaced apart, and as close to where they
// stood as the rest allows. The level is read as verify_lock_and_key reads it (the player's own movement; the locked
// doors cut its floor into rooms); a key must lie where the player can stand with its doors shut. The level's play is
// then the check of a logic-based Benders loop: McpLockKey searches every order of play for the rooms CP-SAT chose, and
// a layout that leaves a goal or treasure unreached, or soft-locks the player, gets the cut that one of its items moves
// to another room, until one plays.
#pragma once

#include "CoreMinimal.h"
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Foundation/Solvers/LockKey/McpLockKey.h"

namespace McpSlice {
namespace Place {
// A place the player stands, cm, and the room (walk group) it is in.
struct FSpot {
  FIntVector At = FIntVector::ZeroValue;
  int32 Room = 0;
};

struct FItem {
  EKindOf Kind = EKindOf::Key;
  int32 KeyType = INDEX_NONE;   // a key's type
  TArray<int32> Domain;         // spots it may take
  FIntVector Home = FIntVector::ZeroValue; // where it stands now
  bool bFar = false;            // as far from the start as can be (else as near its home)
};

// What stays where it is: a key (Type set) or a goal or treasure, in its room at At.
struct FFixed {
  int32 Room = 0;
  int32 KeyType = INDEX_NONE;
  FIntVector At = FIntVector::ZeroValue;
};

struct FInput {
  McpLockKey::FProblem Level;   // rooms, passages, locks and the start; no keys or goals
  FIntVector Start = FIntVector::ZeroValue;
  TArray<FSpot> Spots;
  TArray<FItem> Items;
  TArray<FFixed> Fixed;
  double Spacing = 200.0, Budget = 8.0;
  int32 Seed = 1;
};

struct FOutput {
  bool bPlaced = false, bInfeasible = false, bOptimal = false;
  TArray<int32> Chosen;         // per item, a spot
  McpLockKey::FResult Play;     // the search on the layout chosen
  int32 Cuts = 0;
  double Seconds = 0.0;
  FString Why;
};

/** The rooms the player reaches from the start with every door open, or with the doors of KeyType shut (-1: none). */
TArray<bool> Reachable(const McpLockKey::FProblem &Level, int32 ShutType);
/** The layout of Input's items: CP-SAT, then McpLockKey on what it chose, with a cut per layout that does not play. */
FOutput Solve(const FInput &Input);
} // namespace Place

// What one item asks of where it goes, with the boxes and feet it names as read on the game thread.
struct FAsked {
  FEntity *Entity = nullptr;
  EKindOf Kind = EKindOf::Key;
  AActor *Near = nullptr, *FarFrom = nullptr, *In = nullptr, *Faces = nullptr;
  bool bFarFromStart = false, bWall = false, bFar = false;
  double Within = 300.0, AtLeast = 1000.0;
  FBox NearBox = FBox(ForceInit), FarBox = FBox(ForceInit), InBox = FBox(ForceInit);
  FVector Home = FVector::ZeroVector; // its feet
};

/** One place (McpSlicePlaceJob.cpp): read on the game thread, the level's graph built and the layout solved on a worker
    under a watch on the area read, the actors moved on the game thread. */
struct FPlaceJob {
  // As read on the game thread (ReadPlace).
  FSpec Spec;
  TSharedPtr<FJsonObject> Payload;
  UWorld *World = nullptr; // used only inside the watch's uses
  TArray<FAsked> Asked;    // its entities point into Spec
  McpReach::FMover Mover;
  FVector Start = FVector::ZeroVector;
  FString StartName;
  FBox Bounds = FBox(ForceInit);
  double Margin = 0.0, Began = 0.0, Spacing = 200.0, Budget = 8.0;
  int32 MaxCells = 0, Seed = 1;
  TArray<const AActor *> Ignore;
  TArray<FBox> Boxes; // per lock: what of it blocks the player
  TArray<int32> DoorKeys;
  TArray<bool> DoorConsumes;
  TArray<TPair<FVector, int32>> Stays; // what stays put: its feet, and its key type (INDEX_NONE: a goal or treasure)
  // As solved on the worker (SolvePlace): Code and Why when refused.
  Place::FInput In;
  Place::FOutput Laid;
  FString Why, Code;
};
/** place's solver inputs into Job: spacingCm 0-100000 (default 200), budgetSeconds 0.5-60 (default 8) and seed a
    32-bit whole number (default 1); false with why for any other (McpSliceRead.cpp). */
bool ReadSolver(const TSharedPtr<FJsonObject> &Place, FPlaceJob &Job, FString &OutWhy);
/** Game thread: what the job's Payload asks to place, and the level round it; false with why and code (INVALID_ARGUMENT,
    NOT_A_CHARACTER). */
bool ReadPlace(UWorld &World, FPlaceJob &Job, FString &OutWhy, FString &OutCode);
/** Any thread (Watch, watching the area, holds the queries off the game thread): the layout, or the job's Code
    (NO_START_SURFACE, NO_LAYOUT) and Why. */
void SolvePlace(FPlaceJob &Job, McpAnytime::FWorldWatch *Watch);
/** Game thread: the actors moved where the layout puts them; the report of where each went and what the solver did. */
TSharedPtr<FJsonObject> ApplyPlace(FPlaceJob &Job);

/** The slice read from Payload (ReadSpec) and its items placed as Payload's place asks, off the game thread; Done gets
    the spec and the report on the game thread, in Call's brackets, or null with why and code (as ReadSpec and ReadPlace
    refuse, NO_START_SURFACE, NO_LAYOUT, CONFLICT when the level kept changing in the area read). Given a report, Done
    answers whether the slice was written: when not, the items are put back where they stood, so a refused call moves
    nothing. */
using FPlaced = TFunction<bool(FSpec &Spec, const TSharedPtr<FJsonObject> &Report, const FString &Why, const FString &Code)>;
void PlaceLater(const McpAnytime::FCall &Call, const TSharedPtr<FJsonObject> &Payload, FPlaced Done, int32 Redone = 0);
} // namespace McpSlice
