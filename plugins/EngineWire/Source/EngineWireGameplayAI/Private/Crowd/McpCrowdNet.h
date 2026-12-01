// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The flow network under McpCrowdFlow: residual edges in pairs (Edge ^ 1 is the reverse), Dinic's max flow and
// successive shortest paths for the min-cost flow.
namespace McpCrowdNet
{
inline constexpr double Never = TNumericLimits<double>::Max();

struct FEdge
{
	int32 To;
	int32 Cap;
	double Cost;
};

// A flow network with residual edges in pairs (Edge ^ 1 is the reverse).
struct FNet
{
	TArray<FEdge> Edges;
	TArray<TArray<int32>> Out;

	explicit FNet(int32 Nodes) { Out.SetNum(Nodes); }

	int32 Add(int32 From, int32 To, int32 Cap, double Cost)
	{
		Out[From].Add(Edges.Num());
		Edges.Add({To, Cap, Cost});
		Out[To].Add(Edges.Num());
		Edges.Add({From, 0, -Cost});
		return Edges.Num() - 2;
	}

	/** Dinic's max flow from Source to Sink; the edges keep the flow. */
	int32 MaxFlow(int32 Source, int32 Sink);

	/** Up to Want units of flow at least cost (successive shortest paths with Johnson potentials; every cost starts at 0
	 *  or more). Got says how many went. */
	double MinCostFlow(int32 Source, int32 Sink, int32 Want, int32& Got);
};
} // namespace McpCrowdNet
