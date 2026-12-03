// Copyright (c) 2025 EngineWire Contributors
//
// The last step of library learning (Public/McpEGraphBabble.h): the corpus extracted with the libraries beam extraction
// chose. Beam extraction ranks by tree cost, as babble does; a language whose programs are graphs (a material's
// expressions, where a shared node is one node) asks for bDagCost, and then a library stays only while the corpus's DAG
// cost with it, its body counted once, is lower than without it (greedy removal, the cheapest drop first).

#include "Core/EGraph/Babble/McpEGraphBabbleDetail.h"

#include "Core/EGraph/McpEGraphExtractDetail.h"

namespace McpEGraphBabbleDetail
{
namespace
{
// The applications of each library one root's choice reaches, each class once: the choice is walked as the DAG it is,
// never unfolded into the trees it stands for, which a shared subterm makes exponentially large.
void CountRootUses(const FMcpEGraph& Graph, FMcpEClassId Root, const TMap<FMcpEClassId, FMcpENode>& Choice, const TMap<FName, int32>& LibOf, TArray<int32>& Uses)
{
	TSet<FMcpEClassId> Seen;
	TArray<FMcpEClassId> Stack = {Graph.Find(Root)};
	while (Stack.Num() > 0)
	{
		const FMcpEClassId Id = Graph.Find(Stack.Pop());
		bool bSeen = false;
		Seen.Add(Id, &bSeen);
		const FMcpENode* Node = bSeen ? nullptr : Choice.Find(Id);
		if (!Node)
		{
			continue;
		}
		if (const int32* Lib = LibOf.Find(Node->Op))
		{
			++Uses[*Lib];
		}
		for (const FMcpEClassId Child : Node->Children)
		{
			Stack.Add(Child);
		}
	}
}

struct FEvaluated
{
	FMcpExtraction Extraction;
	TArray<int32> Uses;
	/** The extraction's own measure plus the bodies of the libraries it uses. */
	double Total = 0.0;
	double Bodies = 0.0;
};

bool Evaluate(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FName, int32>& LibOf, TConstArrayView<int32> Allowed,
	const FMcpNodeCost& Base, const FMcpLibResult& Result, EMcpExtractMode Mode, FEvaluated& Out)
{
	auto Cost = [&Base, &LibOf, Allowed](const FMcpEGraph& G, const FMcpENode& Node)
	{
		const int32* Lib = LibOf.Find(Node.Op);
		return Lib ? (Allowed.Contains(*Lib) ? 1.0 : -1.0) : Base(G, Node);
	};
	Out.Extraction = McpExtract(Graph, Roots, Cost, Mode);
	if (!Out.Extraction.bOk)
	{
		return false;
	}
	Out.Uses.Init(0, Result.Libraries.Num());
	for (const FMcpEClassId Root : Roots)
	{
		CountRootUses(Graph, Root, Out.Extraction.Choice, LibOf, Out.Uses);
	}
	Out.Bodies = 0.0;
	for (int32 Lib = 0; Lib < Out.Uses.Num(); ++Lib)
	{
		Out.Bodies += Out.Uses[Lib] > 0 ? Result.Libraries[Lib].BodyCost : 0.0;
	}
	Out.Total = (Mode == EMcpExtractMode::Tree ? Out.Extraction.Cost : Out.Extraction.DagCost) + Out.Bodies;
	return true;
}
} // namespace

bool Finish(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FName, int32>& LibOf, TArray<int32>& Chosen,
	const FMcpNodeCost& Base, const FMcpLibOptions& Options, FMcpLibResult& Result)
{
	const EMcpExtractMode Mode = Options.bDagCost ? EMcpExtractMode::GreedyDag : EMcpExtractMode::Tree;
	FEvaluated Before, After;
	if (!Evaluate(Graph, Roots, LibOf, {}, Base, Result, Mode, Before) || !Evaluate(Graph, Roots, LibOf, Chosen, Base, Result, Mode, After))
	{
		Result.Error = Before.Extraction.bOk ? After.Extraction.Error : Before.Extraction.Error;
		return false;
	}
	while (Options.bDagCost && Chosen.Num() > 0)
	{
		int32 Drop = INDEX_NONE;
		FEvaluated Best = After;
		for (int32 Index = 0; Index < Chosen.Num(); ++Index)
		{
			TArray<int32> Fewer = Chosen;
			Fewer.RemoveAt(Index);
			FEvaluated Tried;
			if (Evaluate(Graph, Roots, LibOf, Fewer, Base, Result, Mode, Tried) && Tried.Total <= Best.Total)
			{
				Best = MoveTemp(Tried);
				Drop = Index;
			}
		}
		if (Drop == INDEX_NONE)
		{
			break;
		}
		Chosen.RemoveAt(Drop);
		After = MoveTemp(Best);
	}
	if (After.Total >= Before.Total)
	{
		Chosen.Reset();
		After = Before; // no library pays for itself
	}
	// Tree costs over the choices, memoized per class: the same sums the unfolded terms would give.
	const FMcpNodeCost Applied = [&LibOf, &Base](const FMcpEGraph& G, const FMcpENode& Node) { return LibOf.Contains(Node.Op) ? 1.0 : Base(G, Node); };
	TMap<FMcpEClassId, double> BeforeMemo, AfterMemo;
	double TreeBefore = 0.0, TreeAfter = After.Bodies;
	for (const FMcpEClassId Root : Roots)
	{
		TreeBefore += McpEGraphExtractDetail::ChoiceTreeCost(Graph, Root, Before.Extraction.Choice, Base, BeforeMemo);
		TreeAfter += McpEGraphExtractDetail::ChoiceTreeCost(Graph, Root, After.Extraction.Choice, Applied, AfterMemo);
	}
	Result.CostBefore = TreeBefore;
	Result.CostAfter = TreeAfter;
	Result.DagBefore = Before.Extraction.DagCost;
	Result.DagAfter = After.Extraction.DagCost + After.Bodies;
	Result.Rewritten = After.Extraction.Terms;
	Result.bRewrittenTruncated = After.Extraction.bTermsTruncated;
	for (int32 Lib = 0; Lib < Result.Libraries.Num(); ++Lib)
	{
		Result.Libraries[Lib].Uses = After.Uses[Lib];
	}
	for (int32 Root = 0; Root < Roots.Num(); ++Root)
	{
		TArray<int32> Uses;
		Uses.Init(0, Result.Libraries.Num());
		CountRootUses(Graph, Roots[Root], After.Extraction.Choice, LibOf, Uses);
		for (int32 Lib = 0; Lib < Uses.Num(); ++Lib)
		{
			if (Uses[Lib] > 0)
			{
				Result.Libraries[Lib].Roots.Add(Root);
			}
		}
	}
	Result.Libraries.RemoveAll([](const FMcpLibrary& Library) { return Library.Uses == 0; });
	return true;
}
} // namespace McpEGraphBabbleDetail
