// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// The crowd planner's solver: who goes where when a crowd's schedule moves on. At each change of period every agent
// takes a place for the period: one of the smart object slots that carries an activity the schedule asks for (each slot
// one agent, each activity exactly as many agents as the schedule says), or the agent's own home. That is a transport
// problem, solved here as a min-cost flow:
//
//   source -> agent (1) -> slot (travel time) -> activity (1) -> sink (the activity's demand)
//                       -> home (travel time to the agent's own home) -> sink (the agents left over)
//
// The schedule must hold for the slowest walker, so the plan is bottleneck first: the smallest travel time T such that a
// flow of every agent exists using only moves of at most T (a binary search on the distinct move times, each step a
// max-flow), then the least total travel among the plans that keep to T (successive shortest paths with potentials).
namespace McpCrowdFlow
{
struct FProblem
{
	int32 Agents = 0;
	int32 Slots = 0;
	TArray<int32> Demand;           // agents each activity needs
	TArray<TArray<int32>> SlotServes; // for each slot, the activities it can serve
	TArray<double> SlotCost;        // Agents x Slots, seconds to walk there; < 0 where there is no way
	TArray<double> HomeCost;        // per agent, seconds to walk home; < 0 where there is no way
};

struct FPlan
{
	bool bComplete = false;          // every agent has a place and every activity its demand
	TArray<int32> Slot;              // per agent: the slot taken, INDEX_NONE for home
	TArray<int32> Activity;          // per agent: the activity served, INDEX_NONE for home
	double Bottleneck = 0.0;         // the slowest move
	double Total = 0.0;              // all moves together
	int32 Placed = 0;                // agents placed when the plan is not complete (the max flow)
	TArray<int32> Short;             // per activity: how many agents it lacks in the best partial plan
};

/** The bottleneck-then-total plan, or (bComplete false) the plan that places the most agents, with Short telling which
 *  activities could not be filled. */
FPlan Solve(const FProblem& Problem);
} // namespace McpCrowdFlow
