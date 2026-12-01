// Copyright (c) 2025 EngineWire Contributors
//
// Walking an extraction choice (one node per class): reachability with a cycle check, DAG and tree cost, and the
// terms it denotes.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphExtractDetail.h"

namespace McpEGraphExtractDetail
{
// The classes a choice reaches from the roots, each once; false when the choice has a cycle or a hole.
bool Reach(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FMcpEClassId, FMcpENode>& Choice, TArray<FMcpEClassId>& OutOrder)
{
	// Post-order depth-first walk with colours: grey on the stack (a grey child is a cycle), black when done.
	TMap<FMcpEClassId, uint8> Colour;
	TArray<TPair<FMcpEClassId, int32>> Stack;
	for (const FMcpEClassId RootId : Roots)
	{
		const FMcpEClassId Root = Graph.Find(RootId);
		if (Colour.Contains(Root))
		{
			continue;
		}
		Stack.Emplace(Root, 0);
		Colour.Add(Root, 1);
		while (Stack.Num() > 0)
		{
			TPair<FMcpEClassId, int32>& Top = Stack.Last();
			const FMcpENode* Node = Choice.Find(Top.Key);
			if (!Node)
			{
				return false;
			}
			if (Top.Value < Node->Children.Num())
			{
				const FMcpEClassId Child = Graph.Find(Node->Children[Top.Value++]);
				const uint8* Seen = Colour.Find(Child);
				if (Seen && *Seen == 1)
				{
					return false;
				}
				if (!Seen)
				{
					Colour.Add(Child, 1);
					Stack.Emplace(Child, 0);
				}
				continue;
			}
			Colour[Top.Key] = 2;
			OutOrder.Add(Top.Key);
			Stack.Pop();
		}
	}
	return true;
}

double ChoiceDagCost(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FMcpEClassId, FMcpENode>& Choice, const FMcpNodeCost& Cost)
{
	TArray<FMcpEClassId> Order;
	if (!Reach(Graph, Roots, Choice, Order))
	{
		return Infinity;
	}
	double Total = 0.0;
	for (const FMcpEClassId Id : Order)
	{
		Total += Cost(Graph, Choice[Id]);
	}
	return Total;
}

double ChoiceTreeCost(const FMcpEGraph& Graph, FMcpEClassId Id, const TMap<FMcpEClassId, FMcpENode>& Choice, const FMcpNodeCost& Cost, TMap<FMcpEClassId, double>& Memo)
{
	Id = Graph.Find(Id);
	if (const double* Known = Memo.Find(Id))
	{
		return *Known;
	}
	const FMcpENode& Node = Choice[Id];
	double Total = Cost(Graph, Node);
	for (FMcpEClassId Child : Node.Children)
	{
		Total += ChoiceTreeCost(Graph, Child, Choice, Cost, Memo);
	}
	Memo.Add(Id, Total);
	return Total;
}

// A term per root from the choice; false when a term would pass MaxNodes (a deeply shared DAG unfolds exponentially:
// its consumers read Choice instead).
bool BuildTerm(const FMcpEGraph& Graph, FMcpEClassId Id, const TMap<FMcpEClassId, FMcpENode>& Choice, FMcpTerm& Out, int32& Budget)
{
	if (--Budget < 0)
	{
		return false;
	}
	const FMcpENode& Node = Choice[Graph.Find(Id)];
	Out.Op = Node.Op;
	Out.Value = Node.Value;
	Out.Atom = Node.Atom;
	Out.Children.SetNum(Node.Children.Num());
	for (int32 Index = 0; Index < Node.Children.Num(); ++Index)
	{
		if (!BuildTerm(Graph, Node.Children[Index], Choice, Out.Children[Index], Budget))
		{
			return false;
		}
	}
	return true;
}
} // namespace McpEGraphExtractDetail
