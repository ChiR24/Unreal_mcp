// Copyright (c) 2025 EngineWire Contributors
//
// Mass agents on the lanes: populate_lanes makes what a game needs for crowds or cars to drive the level's built
// ZoneGraph lanes, from the engine's own runtime classes only (a Mass StateTree that wanders the lanes, an entity config,
// a Mass Spawner on a ZoneGraph spawn point generator), so it runs in a packaged game; verify_lane_agents watches the
// agents in Play. The judging of what was watched is pure, so tests feed it samples by hand.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;

namespace McpLaneAgents
{
// What an agent is: a pedestrian or a car, its size and speed, and the mesh it is drawn with.
struct FProfile
{
	FString Kind = TEXT("pedestrian");
	double RadiusCm = 40.0;
	double SpeedCmS = 140.0;
	double SpeedVariance = 0.1;  // share each agent's desired speed varies by
	double TurnRadiusCm = 0.0;
	FString Mesh = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	FVector MeshScale = FVector(0.8, 0.8, 1.8);
};

bool MakeProfile(const TSharedPtr<FJsonObject>& Payload, FProfile& Out, FString& Error);

// One agent at one moment: where it is, the nearest point of any lane and how far from it the agent may be (half that
// lane's width), and the lane it follows, if any.
struct FSample
{
	uint64 Id = 0;
	FVector At = FVector::ZeroVector;
	FVector LaneAt = FVector::ZeroVector;
	double HalfWidthCm = 0.0;
	double RadiusCm = 0.0;
	int64 Lane = INDEX_NONE;
	bool bOnLane = false;
};

struct FSnapshot
{
	double Seconds = 0.0;  // world time
	TArray<FSample> Agents;
};

struct FJudgeOptions
{
	double StuckCm = 200.0;      // stayed this near one place through the second half of the watch
	double OffLaneSlackCm = 50.0;
	double OverlapShare = 0.5;   // closer than this share of two agents' radii
};

// The verdict on a watch: agents, how many moved, mean speed, lanes driven and the problems (no_agents, no_lane, off_lane,
// stuck, overlap), each with where.
TSharedPtr<FJsonObject> Judge(const TArray<FSnapshot>& Snapshots, int32 LanesTotal, const FJudgeOptions& Options);

bool HandlePopulateLanes(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleVerifyLaneAgents(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** Removes the tickers of watches still running (the module is shutting down). */
void StopWatches();
} // namespace McpLaneAgents
