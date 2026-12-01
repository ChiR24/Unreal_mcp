// Copyright (c) 2025 EngineWire Contributors
//
// Per-class best costs for extraction (Public/McpEGraph.h): egg's tree-cost fixpoint and extraction-gym's
// faster-greedy-dag cost sets, where a subterm shared by two parents is paid once.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphExtractDetail.h"
#include "HAL/PlatformTime.h"

namespace McpEGraphExtractDetail
{
TMap<FMcpEClassId, FBest> TreeCosts(const FMcpEGraph& Graph, const FMcpNodeCost& Cost)
{
	TMap<FMcpEClassId, FBest> Best;
	const TArray<FMcpEClassId> Classes = Graph.Classes();
	for (bool bChanged = true; bChanged;)
	{
		bChanged = false;
		for (const FMcpEClassId Id : Classes)
		{
			const FMcpEClass& EClass = Graph.Class(Id);
			FBest& Current = Best.FindOrAdd(Id);
			for (int32 Index = 0; Index < EClass.Nodes.Num(); ++Index)
			{
				const FMcpENode& Node = EClass.Nodes[Index];
				const double Own = Cost(Graph, Node);
				if (Own < 0.0)
				{
					continue;
				}
				double Total = Own;
				for (FMcpEClassId Child : Node.Children)
				{
					const FBest* ChildBest = Best.Find(Graph.Find(Child));
					if (!ChildBest || ChildBest->Cost == Infinity)
					{
						Total = Infinity;
						break;
					}
					Total += ChildBest->Cost;
				}
				if (Total < Current.Cost)
				{
					Current.Cost = Total;
					Current.Node = Index;
					bChanged = true;
				}
			}
		}
	}
	return Best;
}

TMap<FMcpEClassId, FCostSet> DagCosts(const FMcpEGraph& Graph, const FMcpNodeCost& Cost, double Deadline)
{
	TMap<FMcpEClassId, FCostSet> Sets;
	const TArray<FMcpEClassId> Classes = Graph.Classes();
	// Leaves first, then every class whose children all have a set, repeated until no set gets cheaper. A pass is
	// bounded: the total of each set only falls, and a node is tried only when all its children have sets.
	for (int32 Pass = 0; Pass < 64; ++Pass)
	{
		bool bChanged = false;
		for (const FMcpEClassId Id : Classes)
		{
			const FMcpEClass& EClass = Graph.Class(Id);
			for (int32 Index = 0; Index < EClass.Nodes.Num(); ++Index)
			{
				const FMcpENode& Node = EClass.Nodes[Index];
				const double Own = Cost(Graph, Node);
				if (Own < 0.0)
				{
					continue;
				}
				bool bReady = true;
				bool bCycle = false;
				for (FMcpEClassId Child : Node.Children)
				{
					const FCostSet* ChildSet = Sets.Find(Graph.Find(Child));
					if (!ChildSet || ChildSet->Total == Infinity)
					{
						bReady = false;
						break;
					}
					if (ChildSet->Costs.Contains(Id) || Graph.Find(Child) == Id)
					{
						bCycle = true;
					}
				}
				if (!bReady || bCycle)
				{
					continue;
				}
				// Lower bound first (the largest child set plus self) to skip the union when it cannot win.
				FCostSet& Current = Sets.FindOrAdd(Id);
				double Bound = Own;
				for (FMcpEClassId Child : Node.Children)
				{
					Bound = FMath::Max(Bound, Sets[Graph.Find(Child)].Total + Own);
				}
				if (Bound >= Current.Total)
				{
					continue;
				}
				TMap<FMcpEClassId, double> Union;
				for (FMcpEClassId Child : Node.Children)
				{
					for (const TPair<FMcpEClassId, double>& Item : Sets[Graph.Find(Child)].Costs)
					{
						Union.Add(Item.Key, Item.Value);
					}
				}
				Union.Add(Id, Own);
				double Total = 0.0;
				for (const TPair<FMcpEClassId, double>& Item : Union)
				{
					Total += Item.Value;
				}
				if (Total < Current.Total)
				{
					Current.Costs = MoveTemp(Union);
					Current.Total = Total;
					Current.Node = Index;
					bChanged = true;
				}
			}
		}
		if (!bChanged || FPlatformTime::Seconds() > Deadline)
		{
			break;
		}
	}
	return Sets;
}
} // namespace McpEGraphExtractDetail
