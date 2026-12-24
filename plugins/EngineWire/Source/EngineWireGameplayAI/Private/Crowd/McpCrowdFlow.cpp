// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowdFlow.h"

#include "Crowd/McpCrowdNet.h"

#include "Algo/Unique.h"

namespace McpCrowdFlow
{
namespace
{
struct FLayout
{
	int32 Source, Sink, Home;
	int32 Agent(int32 A) const { return 2 + A; }
	int32 Slot(int32 S) const { return 2 + Agents + S; }
	// What leaves a slot goes through a node of its own, so the slot seats one agent however many activities it serves.
	int32 SlotOut(int32 S) const { return 2 + Agents + Slots + S; }
	int32 Activity(int32 K) const { return 2 + Agents + 2 * Slots + K; }
	int32 Agents, Slots, Activities;
	int32 Nodes() const { return 3 + Agents + 2 * Slots + Activities; }
};

struct FBuilt
{
	McpCrowdNet::FNet Net;
	TArray<int32> SlotEdge;      // Agents x Slots: the agent -> slot edge, or INDEX_NONE
	TArray<int32> HomeEdge;      // per agent
	TArray<TArray<int32>> ServeEdge;  // per slot, per served activity: slot -> activity edge
	TArray<int32> DemandEdge;    // per activity: activity -> sink
	explicit FBuilt(int32 Nodes) : Net(Nodes) {}
};

// The network keeping only moves of at most Limit (Never keeps every move that has a way). With bOpenHome, home takes any
// number of agents: the partial plan, where an activity short of slots leaves its agents at home.
FBuilt Build(const FProblem& P, const FLayout& L, double Limit, bool bOpenHome)
{
	FBuilt Out(L.Nodes());
	double Penalty = 1.0;
	for (const double Cost : P.SlotCost)
	{
		Penalty += FMath::Max(0.0, Cost);
	}
	int32 Demanded = 0;
	for (const int32 D : P.Demand)
	{
		Demanded += D;
	}
	Out.SlotEdge.Init(INDEX_NONE, P.Agents * P.Slots);
	Out.HomeEdge.Init(INDEX_NONE, P.Agents);
	for (int32 A = 0; A < P.Agents; ++A)
	{
		Out.Net.Add(L.Source, L.Agent(A), 1, 0.0);
		for (int32 S = 0; S < P.Slots; ++S)
		{
			const double Cost = P.SlotCost[A * P.Slots + S];
			if (Cost >= 0.0 && Cost <= Limit && P.SlotServes[S].Num())
			{
				Out.SlotEdge[A * P.Slots + S] = Out.Net.Add(L.Agent(A), L.Slot(S), 1, Cost);
			}
		}
		const double Home = P.HomeCost[A];
		if (Home >= 0.0 && Home <= Limit)
		{
			// In the partial plan an agent goes home only when no activity can take it: home costs more than any walk.
			Out.HomeEdge[A] = Out.Net.Add(L.Agent(A), L.Home, 1, bOpenHome ? Home + Penalty : Home);
		}
	}
	Out.ServeEdge.SetNum(P.Slots);
	for (int32 S = 0; S < P.Slots; ++S)
	{
		Out.Net.Add(L.Slot(S), L.SlotOut(S), 1, 0.0);
		for (const int32 K : P.SlotServes[S])
		{
			Out.ServeEdge[S].Add(Out.Net.Add(L.SlotOut(S), L.Activity(K), 1, 0.0));
		}
	}
	for (int32 K = 0; K < P.Demand.Num(); ++K)
	{
		Out.DemandEdge.Add(Out.Net.Add(L.Activity(K), L.Sink, P.Demand[K], 0.0));
	}
	Out.Net.Add(L.Home, L.Sink, bOpenHome ? P.Agents : FMath::Max(0, P.Agents - Demanded), 0.0);
	return Out;
}

void Read(const FProblem& P, const FBuilt& Built, FPlan& Plan)
{
	Plan.Slot.Init(INDEX_NONE, P.Agents);
	Plan.Activity.Init(INDEX_NONE, P.Agents);
	Plan.Bottleneck = 0.0;
	Plan.Total = 0.0;
	Plan.Placed = 0;
	for (int32 A = 0; A < P.Agents; ++A)
	{
		double Cost = -1.0;
		for (int32 S = 0; S < P.Slots; ++S)
		{
			const int32 E = Built.SlotEdge[A * P.Slots + S];
			if (E != INDEX_NONE && Built.Net.Edges[E].Cap == 0)
			{
				Plan.Slot[A] = S;
				Cost = P.SlotCost[A * P.Slots + S];
				for (int32 J = 0; J < Built.ServeEdge[S].Num(); ++J)
				{
					if (Built.Net.Edges[Built.ServeEdge[S][J]].Cap == 0)
					{
						Plan.Activity[A] = P.SlotServes[S][J];
					}
				}
				break;
			}
		}
		if (Plan.Slot[A] == INDEX_NONE && Built.HomeEdge[A] != INDEX_NONE && Built.Net.Edges[Built.HomeEdge[A]].Cap == 0)
		{
			Cost = P.HomeCost[A];
		}
		if (Cost >= 0.0)
		{
			++Plan.Placed;
			Plan.Bottleneck = FMath::Max(Plan.Bottleneck, Cost);
			Plan.Total += Cost;
		}
	}
	Plan.Short.Init(0, P.Demand.Num());
	for (int32 K = 0; K < P.Demand.Num(); ++K)
	{
		Plan.Short[K] = Built.Net.Edges[Built.DemandEdge[K]].Cap;  // demand left unsent
	}
}
} // namespace

FPlan Solve(const FProblem& P)
{
	FLayout L;
	L.Agents = P.Agents;
	L.Slots = P.Slots;
	L.Activities = P.Demand.Num();
	L.Source = 0;
	L.Sink = 1;
	L.Home = L.Nodes() - 1;
	FPlan Plan;

	// Can everyone be placed at all?
	{
		FBuilt All = Build(P, L, McpCrowdNet::Never, false);
		if (All.Net.MaxFlow(L.Source, L.Sink) < P.Agents)
		{
			// No: the plan that fills the most of each activity, everyone else at home, at least total travel.
			FBuilt Partial = Build(P, L, McpCrowdNet::Never, true);
			int32 Got = 0;
			Partial.Net.MinCostFlow(L.Source, L.Sink, P.Agents, Got);
			Read(P, Partial, Plan);
			Plan.bComplete = false;
			return Plan;
		}
	}
	// The least bottleneck: binary search on the distinct move times.
	TArray<double> Times;
	for (const double Cost : P.SlotCost)
	{
		if (Cost >= 0.0)
		{
			Times.Add(Cost);
		}
	}
	for (const double Cost : P.HomeCost)
	{
		if (Cost >= 0.0)
		{
			Times.Add(Cost);
		}
	}
	Times.Sort();
	Times.SetNum(Algo::Unique(Times));
	int32 Low = 0, High = Times.Num() - 1;
	while (Low < High)
	{
		const int32 Mid = (Low + High) / 2;
		FBuilt Trial = Build(P, L, Times[Mid], false);
		if (Trial.Net.MaxFlow(L.Source, L.Sink) == P.Agents)
		{
			High = Mid;
		}
		else
		{
			Low = Mid + 1;
		}
	}
	const double Limit = Times.Num() ? Times[Low] : 0.0;
	FBuilt Best = Build(P, L, Limit, false);
	int32 Got = 0;
	Best.Net.MinCostFlow(L.Source, L.Sink, P.Agents, Got);
	Read(P, Best, Plan);
	Plan.bComplete = Got == P.Agents;
	return Plan;
}
} // namespace McpCrowdFlow
