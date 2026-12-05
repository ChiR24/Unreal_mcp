// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// manage_level_structure generate_dungeon (E2): a grid dungeon of locked doors and their keys that is playable by
// construction. The layout is the answer set of a program whose rules are playability itself (every key reached
// before its door, every door needed, the goal behind the last one, no floor cut off), solved by clingo (McpAsp); an
// impossible request comes back with the rules that conflict. Each layout is checked again by an independent search
// over the grid here, and, once built, by verify_lock_and_key on the level's real collision.
namespace McpDungeon
{
/** The request, in grid cells (the border ring is always wall). */
struct FSpec
{
    int32 Width = 12, Height = 12;
    int32 MinFloor = 40, MaxFloor = 80;
    int32 MinDistance = 10; // start to goal, in cells along the grid (Manhattan)
    int32 Keys = 1;         // doors, each opened by its own key, in a chain
    int32 Treasures = 0;
    int32 Seed = 0;
    double BudgetSeconds = 10.0;
};

/** A layout: cells are (x, y) from 1, Keys[i] opens Doors[i]. */
struct FLayout
{
    TSet<FIntPoint> Floor;
    FIntPoint Start = FIntPoint::ZeroValue, Goal = FIntPoint::ZeroValue;
    TArray<FIntPoint> Keys, Doors, Treasures;
};

/** Each rule of the program by name, in the order a conflict lists them. */
const TArray<FString>& RuleNames();

/** The program for Spec (constants written in), every rule guarded by rule(Name). */
FString Program(const FSpec& Spec);

/** Conflicts found by counting before any search (each as the rules that cannot all hold, every one of them needed,
 *  with why): the solver's counting rules are where a minimal conflict takes it longest to prove. */
TArray<TPair<TArray<FString>, FString>> Lint(const FSpec& Spec);

enum class EOutcome : uint8 { Layout, Impossible, Timeout, Error };

struct FGenerated
{
    EOutcome Outcome = EOutcome::Error;
    FLayout Layout;
    TArray<FString> Conflict; // Impossible: the rules that cannot all hold (as small as the budget allowed)
    FString Why;              // Impossible by counting: the arithmetic; Error: the solver's message
    bool bMinimal = false;    // Impossible: every rule of Conflict is needed for it
    double Seconds = 0.0;
};

FGenerated Generate(const FSpec& Spec);

/** The independent check: breadth-first over the grid with doors shut until their keys are held. Empty when the
 *  layout is playable as Spec asks, else each failure (key_unreachable, door_skippable, goal_unreachable, ...). */
TArray<FString> Check(const FLayout& Layout, const FSpec& Spec);

/** Rows of the grid, top row first: # wall, . floor, S start, G goal, a-d keys, A-D their doors, T treasure. */
TArray<FString> Rows(const FLayout& Layout, const FSpec& Spec);

/** Where the dungeon is built and with what. */
struct FBuild
{
    FVector Origin = FVector::ZeroVector; // the floor's top at cell (1, 1)
    double CellSize = 400.0, WallHeight = 300.0;
    FString Name;
    UClass* KeyClass = nullptr;  // else a small cube the player walks through
    UClass* DoorClass = nullptr; // spanning its local Y, its origin on the floor; else a cube that fills the doorway
    class UMaterialInterface* Material = nullptr; // on the cubes (floor, walls, doors, keys, treasures)
};

/** Spawns floor, walls, doors, keys, treasures, start and goal (one undo step), tagged for verify_lock_and_key:
 *  mcp.lock:keyN on door N, mcp.key:keyN on key N, mcp.goal on the goal. Returns the labels by role. */
TSharedPtr<FJsonObject> Build(UWorld* World, const FLayout& Layout, const FSpec& Spec, const FBuild& Where, FString& OutStart,
                              FString& OutGoal, TArray<FString>& OutKeys, TArray<FString>& OutDoors, int32& OutSpawned);

bool HandleGenerateDungeon(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpDungeon
