// Copyright (c) 2025 EngineWire Contributors
//
// Extraction from an e-graph (Public/McpEGraph.h): the cheapest term of each root class.
// - Tree: egg's fixpoint extractor; each class's best node by node cost plus its children's best costs.
// - GreedyDag: each class's best node by the cost of the set of distinct nodes under it (extraction-gym's
//   faster-greedy-dag), so a subterm shared by two parents is paid once, as a compiler that merges common
//   subexpressions pays it.
// - ExactDag: the same objective solved exactly as an answer-set program (one node per needed class, the chosen
//   class graph acyclic by clingo's #edge propagator, #minimize the chosen nodes' costs), started from the greedy
//   choice as a domain heuristic, so the first model is the greedy one and every later model is cheaper.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphExtractDetail.h"
#include "HAL/PlatformTime.h"

FMcpNodeCost McpAstSizeCost()
{
	return [](const FMcpEGraph&, const FMcpENode&) { return 1.0; };
}

FMcpExtraction McpExtract(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const FMcpNodeCost& Cost, EMcpExtractMode Mode, double BudgetSeconds)
{
	using namespace McpEGraphExtractDetail;
	FMcpExtraction Out;
	Out.Mode = Mode;
	const double Began = FPlatformTime::Seconds();
	if (Graph.IsDirty())
	{
		Out.Error = TEXT("the e-graph has unions not yet rebuilt");
		return Out;
	}

	// Tree choice always: it is the fallback for a class the DAG pass leaves without a set.
	const TMap<FMcpEClassId, FBest> Tree = TreeCosts(Graph, Cost);
	TMap<FMcpEClassId, FMcpENode> TreeChoice;
	for (const TPair<FMcpEClassId, FBest>& Item : Tree)
	{
		if (Item.Value.Node != INDEX_NONE)
		{
			TreeChoice.Add(Item.Key, Graph.Class(Item.Key).Nodes[Item.Value.Node]);
		}
	}
	for (const FMcpEClassId Root : Roots)
	{
		if (!TreeChoice.Contains(Graph.Find(Root)))
		{
			Out.Error = FString::Printf(TEXT("class e%d has no finite term: every node in it depends on itself or on a node priced out"), Graph.Find(Root));
			return Out;
		}
	}
	Out.Choice = TreeChoice;

	if (Mode != EMcpExtractMode::Tree)
	{
		const TMap<FMcpEClassId, FCostSet> Sets = DagCosts(Graph, Cost, Began + BudgetSeconds * 0.25);
		TMap<FMcpEClassId, FMcpENode> Greedy = TreeChoice;
		for (const TPair<FMcpEClassId, FCostSet>& Item : Sets)
		{
			if (Item.Value.Node != INDEX_NONE)
			{
				Greedy.Add(Item.Key, Graph.Class(Item.Key).Nodes[Item.Value.Node]);
			}
		}
		// The greedy choice mixes per-class optima, which can loop or cost more than the tree choice in DAG terms; keep
		// whichever of the two is an acyclic, cheaper DAG.
		if (ChoiceDagCost(Graph, Roots, Greedy, Cost) < ChoiceDagCost(Graph, Roots, TreeChoice, Cost))
		{
			Out.Choice = MoveTemp(Greedy);
		}
		if (Mode == EMcpExtractMode::ExactDag)
		{
			TMap<FMcpEClassId, FMcpENode> Exact;
			bool bOptimal = false;
			double Slack = 0.0;
			const double Remaining = FMath::Max(BudgetSeconds - (FPlatformTime::Seconds() - Began), 0.05);
			FString SolveError;
			if (SolveExact(Graph, Roots, Cost, Out.Choice, Remaining, Exact, bOptimal, Slack, SolveError))
			{
				if (ChoiceDagCost(Graph, Roots, Exact, Cost) <= ChoiceDagCost(Graph, Roots, Out.Choice, Cost))
				{
					Out.Choice = MoveTemp(Exact);
				}
				Out.bOptimal = bOptimal;
				Out.OptimalWithin = Slack;
			}
			else
			{
				Out.Error = SolveError; // the greedy choice stands; the error says why it is not proven optimal
			}
		}
	}

	// Keep only what the roots reach.
	TArray<FMcpEClassId> Order;
	if (!Reach(Graph, Roots, Out.Choice, Order))
	{
		Out.Error = TEXT("the chosen nodes form a cycle");
		return Out;
	}
	TMap<FMcpEClassId, FMcpENode> Used;
	for (const FMcpEClassId Id : Order)
	{
		Used.Add(Id, Out.Choice[Id]);
	}
	Out.Choice = MoveTemp(Used);
	Out.DagCost = 0.0;
	for (const FMcpEClassId Id : Order)
	{
		Out.DagCost += Cost(Graph, Out.Choice[Id]);
	}
	if (Mode == EMcpExtractMode::Tree)
	{
		TMap<FMcpEClassId, double> Memo;
		Out.Cost = 0.0;
		for (const FMcpEClassId Root : Roots)
		{
			Out.Cost += ChoiceTreeCost(Graph, Root, Out.Choice, Cost, Memo);
		}
	}
	else
	{
		Out.Cost = Out.DagCost;
	}
	constexpr int32 TermNodes = 1000000;
	int32 Budget = TermNodes;
	for (const FMcpEClassId Root : Roots)
	{
		FMcpTerm& Term = Out.Terms.AddDefaulted_GetRef();
		if (!BuildTerm(Graph, Root, Out.Choice, Term, Budget))
		{
			Out.Terms.Reset();
			Out.bTermsTruncated = true;
			const FString Note = FString::Printf(TEXT("the terms would pass %d nodes unfolded, so none was built (the choice is the result)"), TermNodes);
			Out.Error = Out.Error.IsEmpty() ? Note : Out.Error + TEXT("; ") + Note;
			break;
		}
	}
	Out.bOk = true;
	Out.Seconds = FPlatformTime::Seconds() - Began;
	return Out;
}

double McpDagCost(const FMcpEGraph& Graph, TConstArrayView<FMcpTerm> Terms, const FMcpNodeCost& Cost)
{
	// Each distinct subterm once: hash-cons the terms into a fresh graph of their own and price its nodes.
	FMcpEGraph Scratch(&Graph.Analysis());
	TArray<FMcpEClassId> Roots;
	for (const FMcpTerm& Term : Terms)
	{
		Roots.Add(Scratch.AddTerm(Term));
	}
	double Total = 0.0;
	for (const FMcpEClassId Id : Scratch.Classes())
	{
		for (const FMcpENode& Node : Scratch.Class(Id).Nodes)
		{
			Total += Cost(Scratch, Node);
		}
	}
	return Total;
}
