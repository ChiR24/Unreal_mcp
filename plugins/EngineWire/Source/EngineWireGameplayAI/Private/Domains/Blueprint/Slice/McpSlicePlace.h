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

/** The slice's items placed as Payload's place asks, the actors moved; OutReport says where each went and what the
    solver did. False with why and code (INVALID_ARGUMENT, NOT_A_CHARACTER, NO_START_SURFACE, NO_LAYOUT). */
bool PlaceItems(UWorld &World, FSpec &Spec, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FJsonObject> &OutReport, FString &OutWhy,
                FString &OutCode);
} // namespace McpSlice
