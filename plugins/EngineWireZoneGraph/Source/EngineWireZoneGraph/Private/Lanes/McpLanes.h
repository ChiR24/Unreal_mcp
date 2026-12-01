// Copyright (c) 2025 EngineWire Contributors
//
// Lane graphs (T023): the level's built ZoneGraph lanes read into a plain graph, the checks run on it, the shapes that
// build one from road splines, and a traffic simulation on it. The graph code is pure, so tests build graphs by hand.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

class AActor;
class UEngineWireSubsystem;
class UWorld;
class FMcpBridgeWebSocket;

namespace McpLanes
{
struct FLane
{
	TArray<FVector> Points;
	float Width = 0.0f;
	uint32 Tags = 0;
	int32 Zone = INDEX_NONE;
	TArray<int32> Next;  // lanes it leads into
	TArray<int32> Adjacent;  // lanes beside it, in its zone (an agent may change to one)
	TArray<int32> Prev;
	double Length = 0.0;
	AActor* Data = nullptr;  // the ZoneGraphData actor holding it

	FVector Middle() const;
	FVector At(double Distance, FVector* Direction = nullptr) const;
};

struct FGraph
{
	TArray<FLane> Lanes;
	// Lanes per zone: a polygon zone (an intersection) holds lanes that cross or merge.
	TArray<TArray<int32>> Zones;

	void Finish();  // lengths and Prev from Next
};

// Strongly connected components (Tarjan, iterative): each lane's component, and the largest one's id.
TArray<int32> Components(const FGraph& Graph, int32& Largest, int32& Count);

// The tightest turn along a polyline: the smallest radius of the circle through three points about MinStep apart
// (2D), and where. A straight line gives infinity.
double TightestRadius(const TArray<FVector>& Points, double MinStep, FVector& At);

// Where two lanes' polylines cross in 2D, away from the ends they share.
bool Cross(const FLane& A, const FLane& B, FVector& At);

// The lanes each lane conflicts with: lanes of the same zone that cross it, or end where it ends from elsewhere.
TArray<TArray<int32>> Conflicts(const FGraph& Graph);

struct FAgent
{
	double WidthCm = 180.0;
	double HeightCm = 160.0;
	double TurnRadiusCm = 0.0;  // 0: any turn
};

// Roads into lane shapes. A road is a polyline (a spline sampled densely); roads are cut where one ends on another
// (within JoinCm) and where two cross, and the cuts and free ends are joined into nodes. A node where two pieces meet
// straight on joins them end to end; any other node with two or more pieces is an intersection, its pieces trimmed
// TrimCm back from it. A node with one piece is a dead end.
struct FRoad
{
	FString Name;
	TArray<FVector> Points;
	bool bClosed = false;
};

struct FPiece
{
	int32 Road = INDEX_NONE;
	TArray<FVector> Points;
	int32 StartNode = INDEX_NONE;
	int32 EndNode = INDEX_NONE;
};

// Where a road piece meets an intersection shape: its trimmed end, the way into the intersection from it, and whether the
// piece's own direction runs into the intersection (it ends there) or out of it (it starts there).
struct FConnector
{
	FVector At = FVector::ZeroVector;
	FVector Inward = FVector::ZeroVector;
	bool bEnters = true;
};

struct FNode
{
	FVector At = FVector::ZeroVector;
	TArray<TPair<int32, bool>> Ends;  // piece, at its end (else at its start)
	bool bJunction = false;           // an intersection shape
	TArray<FConnector> Connectors;  // for a junction, round it

};

struct FPlan
{
	TArray<FPiece> Pieces;
	TArray<FNode> Nodes;
	TArray<FString> TooShort;  // roads with a piece shorter than its trims
};

void PlanRoads(const TArray<FRoad>& Roads, double JoinCm, double TrimCm, FPlan& Out);

// Traffic on a lane graph: cars that follow the car ahead by the Intelligent Driver Model (Treiber, Hennecke and
// Helbing 2000), slow for bends (a lane's limit is the speed whose sideways pull on its tightest bend is LateralCmS2),
// pick a random next lane at each lane's end, and enter an intersection lane only when no lane conflicting with it holds
// or has claimed a car and the lane after it has room; a car that reaches a dead end leaves (stranded).
struct FTrafficOptions
{
	int32 Vehicles = 20;
	double Seconds = 300.0;
	double SpeedCmS = 1400.0;
	double StepSeconds = 0.1;
	int32 Seed = 1;
	double LengthCm = 450.0;
	double GapCm = 200.0;
	double HeadwaySeconds = 1.5;
	double AccelCmS2 = 150.0;
	double BrakeCmS2 = 250.0;
	double LateralCmS2 = 300.0;
};

struct FTraffic
{
	int32 Placed = 0;
	double SimSeconds = 0.0;
	int32 Trips = 0;           // lanes driven to their end
	double MeanSpeedCmS = 0.0;
	double GridlockAt = -1.0;  // when every car had stood still for 30 s (-1: never)
	TArray<int32> GridlockLanes;
	TArray<int32> JamLanes;    // lanes where a car stood a minute or more while others moved
	TArray<FVector> Stranded;  // where cars reached a dead end
	TArray<int32> LaneTrips;
	TArray<double> LaneLimit;
};

FTraffic Simulate(const FGraph& Graph, const TArray<TArray<int32>>& Conflict, const FTrafficOptions& Options);

// The graph of the world's built lanes (every ZoneGraphData actor), with the data actors and whether a shape changed
// since the last build.
bool Read(UWorld* World, FGraph& Out, TArray<AActor*>& Stale, FString& Error);

// A verdict on the world's lanes for that agent: Result, problems and verdict. False when the world has no lanes.
bool Judge(UWorld* World, const FAgent& Agent, bool bGround, TSharedPtr<FJsonObject>& Result, FString& Error);

void AddProblem(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FString& Text, const TArray<TSharedPtr<FJsonValue>>& At, int32 Count = -1);
TSharedPtr<FJsonValue> Point(const FVector& At);

bool HandleVerifyLaneGraph(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBuildLaneGraph(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSimulateTraffic(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLanes
