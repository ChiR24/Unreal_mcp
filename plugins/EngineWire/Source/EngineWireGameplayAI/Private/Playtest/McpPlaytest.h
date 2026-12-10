// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class AActor;
class ACharacter;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// A bot playtest by Go-Explore (Ecoffet et al., Nature 2021): the bot's places are binned into cells, an archive keeps
// for each cell the shortest way found there and the bot's state on arrival, and each round picks a cell (the less
// often picked and seen the likelier), returns the bot to it and explores from there with random actions held for a
// while (walk one of eight ways, with or without a jump). The play world is stepped by hand at a fixed rate, so the
// engine's own movement and collision decide every step, faster than real time.
namespace McpPlaytest
{
struct FAction
{
	int32 Way = 0;          // 0..7, 45 degrees apart; 8 stands still
	bool bJump = false;
	double Seconds = 0.5;
};

struct FCell
{
	FIntVector Key = FIntVector::ZeroValue;
	FVector Feet = FVector::ZeroVector;
	FRotator Facing = FRotator::ZeroRotator;
	int32 Parent = INDEX_NONE;
	TArray<FAction> Actions;  // from the parent's state to this cell
	int32 Depth = 0;          // actions from the start
	int32 Chosen = 0;
	int32 Seen = 0;
};

struct FOptions
{
	double CellCm = 100.0;
	double CellZCm = 50.0;
	double StepSeconds = 1.0 / 30.0;
	double BudgetSeconds = 600.0;   // simulated
	double WallSeconds = 120.0;     // real: the run holds the editor, so it stops here whatever simulated time is left
	int32 ActionsPerRound = 10;
	int32 Seed = 1;
	double GoalRadiusCm = 100.0;
	FBox Area = FBox(ForceInit);    // leaving it is out of bounds; empty: only falling below KillZ is
	double KillZ = -1e9;
	TArray<FVector> Goals;
	bool bStopAtGoals = true;
};

struct FGoal
{
	FVector At = FVector::ZeroVector;
	int32 Cell = INDEX_NONE;        // the first cell reached within the radius
	double AtSeconds = -1.0;        // simulated time it was first reached
	bool bReplayed = false;         // the action list from the start reached it again
	double NearestCm = TNumericLimits<double>::Max();
};

struct FRun
{
	TArray<FCell> Cells;
	TArray<FGoal> Goals;
	TArray<FVector> OutOfBounds;    // the last floor before the bot left the level
	int32 Rounds = 0;
	double SimSeconds = 0.0;
	double StartFeet = 0.0;
	bool bBotLost = false;          // the bot was destroyed and could not be placed again
	bool bSpawnFailed = false;      // the bot could not be spawned at all (not a missing floor)
	bool bWallTimeHit = false;      // stopped by WallSeconds before the simulated budget ran out
};

/** The cell a point falls in. */
FIntVector CellKey(const FVector& Feet, const FOptions& Options);

/** The archive cell to explore from: weighted by 1/sqrt(1 + chosen) + 0.5/sqrt(1 + seen). */
int32 Pick(const TArray<FCell>& Cells, FRandomStream& Random);

/** The actions from the start to Cell. */
TArray<FAction> PathTo(const TArray<FCell>& Cells, int32 Cell);

/** The height a bot stands at on Actor: the top of its colliding components, or its location's when none collides (a
 *  Target Point, an empty actor), whose bounding box is empty. */
double StandHeight(const AActor& Actor);

/** Go-Explore in the play world with a bot of BotClass placed at Start. */
FRun Explore(UWorld* World, UClass* BotClass, const FVector& Start, const FOptions& Options);

bool HandleRunBotPlaytest(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleVerifyNneModel(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPlaytest
