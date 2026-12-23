// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Crowd/McpCrowdFlow.h"
#include "Crowd/McpSmartObjects.h"

class AActor;
class FJsonObject;
class FJsonValue;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// A crowd's day on the level's smart objects. A schedule is rows: from hour to hour (past midnight when to is earlier),
// so many agents do an activity (a gameplay tag the slots carry). The day splits into periods where the rows change; at
// each period's start every agent walks to its place for the period, a slot of an activity that period needs or its
// home, chosen by McpCrowdFlow from where the period before left them so that period's slowest walk is as short as it
// can be (each period in turn, not the day as one; the walk back to the first period is checked, not chosen). Walks are navmesh paths at the agents' walk
// speed, and a walk that takes more than arriveWithinPercent of its period arrives late.
class UBlueprint;

namespace McpCrowd
{
inline const TCHAR* PlanTag = TEXT("McpCrowdSchedule");

struct FRow
{
	FGameplayTag Activity;
	int32 From = 0;  // minutes past midnight
	int32 To = 0;
	int32 Agents = 0;
	bool Covers(int32 Minute) const;
};

struct FPeriod
{
	int32 From = 0;            // minutes
	int32 Minutes = 0;         // length
	TArray<int32> Demand;      // per activity in FSchedule::Activities
};

struct FSchedule
{
	TArray<FRow> Rows;
	TArray<FGameplayTag> Activities;  // the distinct activities of the rows
	TArray<FPeriod> Periods;           // in time order from midnight
	int32 MostAgents = 0;              // the most any period needs together
};

/** Rows parsed and split into periods; false with Error (INVALID_ARGUMENT) on a malformed row. */
bool ParseSchedule(const TArray<TSharedPtr<FJsonValue>>& Rows, FSchedule& Out, FString& Error);

/** The periods of rows already parsed (ParseSchedule uses it; the stored plan's rows come back through it). */
void Split(FSchedule& Schedule);

/** Where the agents stand, and what it takes to get from one place to another. */
struct FSite
{
	UWorld* World = nullptr;
	McpSmartObjects::FLevel Level;
	TArray<FVector> Stand;      // per slot: the navmesh point an agent stands on (unusable slots keep their own point)
	TArray<FString> Unusable;   // per slot: empty, or why no agent can use it (disabled, off_navmesh, blocked)
	double RadiusCm = 34.0;
	double HalfHeightCm = 88.0;
	double WalkCmS = 600.0;
	TMap<TPair<FIntVector, FIntVector>, double> Paths; // navmesh path lengths, from one end (to the cm) to the other

	/** Navmesh path length from A to B, < 0 when there is no complete path. */
	double PathCm(const FVector& A, const FVector& B);
};

struct FSiteOptions
{
	TArray<FString> Objects;
	double RadiusCm = 0.0;      // 0: the navmesh's agent radius
	double HalfHeightCm = 0.0;  // 0: half the navmesh's agent height
	double WalkCmS = 600.0;
};

/** The level's smart objects with each slot's standing point and use checked. */
FSite Survey(UWorld* World, const FSiteOptions& Options);

/** A day's plan: per period, per agent, the slot taken (INDEX_NONE home) and its walk. */
struct FDay
{
	TArray<FVector> Homes;
	TArray<TArray<int32>> Slot;       // [period][agent]
	TArray<TArray<int32>> Activity;   // [period][agent] the schedule activity the flow sent it for, INDEX_NONE home
	TArray<TArray<double>> Walk;      // [period][agent] seconds, < 0 no way
	TArray<TArray<int32>> Short;      // [period][activity] agents missing
	TArray<double> WrapWalk;          // per agent: the walk from the day's last place back to the first period's
	int32 StartPeriod = 0;            // the period the agents leave home in
	bool bComplete = true;
};

/** Plans each period in turn from where the agents were, the agents leaving their homes at StartPeriod; the walk from
 *  the day's last places back to the first is checked as WrapWalk. Only Survey's usable slots are used. */
FDay Plan(FSite& Site, const FSchedule& Schedule, const TArray<FVector>& Homes, int32 StartPeriod);

/** The period holding Minute. */
int32 PeriodAt(const FSchedule& Schedule, int32 Minute);

/** Up to Count standing points on the navmesh round Centre, at least Spacing apart. */
TArray<FVector> HomesAround(UWorld* World, const FVector& Centre, int32 Count, double Spacing);
/** Why fewer than Agents homes were found round Centre (Found of them, Spacing apart), for HOME_OFF_NAVMESH. */
FString HomesShortWhy(const FVector& Centre, int32 Found, int32 Agents, double Spacing);

/** A plan as the game holds it: an actor of a Blueprint with the CrowdSchedule behaviour
 *  (Resources/Recipes/AI/CrowdSchedule.json), whose ScheduleTargetAt(Index, Seconds) gives agent Index its place. */
struct FStored
{
	FSchedule Schedule;                 // rebuilt from the stored rows
	TArray<FVector> Homes;
	TArray<FVector> Targets;            // [agent * periods + period]
	TArray<double> Yaws;
	TArray<FName> Activities;           // None: home
	double SecondsPerHour = 60.0;
	double StartHour = 0.0;
	double WalkCmS = 600.0;
	double ArrivePercent = 25.0;
	int32 Agents() const { return Homes.Num(); }
};

/** The plan's variables; false with Error when the actor holds no plan or its arrays disagree. */
bool ReadPlan(AActor* Actor, FStored& Out, FString& Error);

/** Writes Day into the actor (Modify first, so it can be undone). */
void WritePlan(AActor* Actor, const FSite& Site, const FSchedule& Schedule, const FDay& Day, double SecondsPerHour, double StartHour,
	double ArrivePercent);

/** An actor label or name, or [x, y, z]. False with Error naming what was not found. */
bool Point(UWorld* World, const TSharedPtr<FJsonValue>& Value, FVector& Out, FString& Error);

struct FJudged
{
	TSharedPtr<FJsonObject> Result;
	FString Message;
	FString ErrorCode;
	bool bOk = false;
};

/** verify_crowd_schedule on the open level; false (ErrorCode, Message) when it cannot run. */
bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out);
/** verify_smart_objects on the open level. */
bool JudgeObjects(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out);

/** Where an agent Blueprint's seat obstacle is kept: beside it, <agent>_Obstacle (AgentPath an asset or object path). */
FString SeatObstaclePath(const FString& AgentPath);
/** Whether Blueprint holds nothing but a seat obstacle: an Actor Blueprint whose only component is the CrowdObstacle nav
 *  modifier, with no variables, functions or graph nodes of its own. Only such a Blueprint is reused as an agent's obstacle. */
bool HoldsOnlySeatObstacle(const UBlueprint* Blueprint);
/** Before anything is written: the agent's seat obstacle can be made or reused at SeatObstaclePath (a path the caller may
 *  write, holding nothing or a Blueprint that HoldsOnlySeatObstacle). False with Code and Error otherwise; an asset of the
 *  project's own there is ASSET_EXISTS, left as it is. */
bool CheckSeatObstacle(const UBlueprint* Agent, FString& Code, FString& Error);
/** Whether Blueprint is some agent's seat obstacle: it HoldsOnlySeatObstacle and carries its CrowdObstacle nav modifier. */
bool IsSeatObstacle(const UBlueprint* Blueprint);
/** Whether the asset at Path (an asset or object path) is some agent's seat obstacle; nothing is made or changed. */
bool IsSeatObstacleAt(const FString& Path);
/** What SeatObstacleBlueprint changed in one plan call, so that a later step of the call that fails puts it back. */
struct FSeatObstacleBefore
{
	TWeakObjectPtr<UBlueprint> Obstacle;     // the obstacle Blueprint, once found or made
	bool bMade = false;                      // the call made the asset
	bool bChanged = false;                   // the call changed and saved an asset that was there
	bool bHadModifier = false;               // it carried its CrowdObstacle nav modifier before the call
	FVector Extent = FVector::ZeroVector;    // that modifier's failsafe box before the call
	TWeakObjectPtr<UClass> Area;             // and its area class
};
/** The agent's seat obstacle Blueprint (at SeatObstaclePath: a CrowdObstacle nav modifier, Null area, the agent capsule's
 *  size), made or updated, compiled and saved; one already that size, and saved so, is left unwritten. FollowCrowdSchedule spawns one
 *  where its agent settles. Null, Error (also when CheckSeatObstacle refuses). Before, when given, records what the call
 *  changed for PutBackSeatObstacle. */
UBlueprint* SeatObstacleBlueprint(const UBlueprint* Agent, FString& Error, FSeatObstacleBefore* Before = nullptr);
/** Puts back what SeatObstacleBlueprint changed (Before): an obstacle the call made is deleted, one it changed gets its
 *  earlier nav modifier back and is saved again. Gives a sentence for the refusal on what could not be; empty when all was. */
FString PutBackSeatObstacle(FSeatObstacleBefore& Before);
/** The actor tag every agent plan_crowd_schedule places carries. */
extern const FName AgentTag;
/** Removes the agents an earlier plan of the crowd placed (labelled Prefix), those in the levels the caller may reach; Out says
 *  when a level outside them is loaded (leftOut). */
void RemoveAgents(UWorld& World, const FString& Prefix, const TSharedPtr<FJsonObject>& Out);
/** Switches each Static navmesh of the level to Dynamic Modifiers Only, so those holes are cut in the game; returns
 *  each navmesh's mode by label. */
FString CrowdNavmeshCutsObstacles(UWorld* World);

bool HandleVerifySmartObjects(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandlePlaceSmartObjects(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleVerifyCrowdSchedule(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandlePlanCrowdSchedule(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpCrowd
