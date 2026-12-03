// Copyright (c) 2025 EngineWire Contributors
//
// What the extraction source files share (Private/Core/EGraph): per-class best costs for the tree and greedy DAG
// extractors, choice walks and the exact answer-set extraction.

#pragma once

#include "CoreMinimal.h"
#include "McpEGraph.h"

namespace McpEGraphExtractDetail
{
constexpr double Infinity = TNumericLimits<double>::Max();

struct FBest
{
	double Cost = Infinity;
	int32 Node = INDEX_NONE;
};

/** The distinct (class -> own cost) under a choice, as extraction-gym's faster-greedy-dag keeps them. */
struct FCostSet
{
	TMap<FMcpEClassId, double> Costs;
	double Total = Infinity;
	int32 Node = INDEX_NONE;
};

/** Tree costs: a fixpoint over classes, as egg's Extractor::find_costs. */
TMap<FMcpEClassId, FBest> TreeCosts(const FMcpEGraph& Graph, const FMcpNodeCost& Cost);
/** Greedy DAG costs, stopping at Deadline (FPlatformTime seconds). */
TMap<FMcpEClassId, FCostSet> DagCosts(const FMcpEGraph& Graph, const FMcpNodeCost& Cost, double Deadline);
/** The classes a choice reaches from the roots, each once; false when the choice has a cycle or a hole. */
bool Reach(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FMcpEClassId, FMcpENode>& Choice, TArray<FMcpEClassId>& OutOrder);
double ChoiceDagCost(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const TMap<FMcpEClassId, FMcpENode>& Choice, const FMcpNodeCost& Cost);
double ChoiceTreeCost(const FMcpEGraph& Graph, FMcpEClassId Id, const TMap<FMcpEClassId, FMcpENode>& Choice, const FMcpNodeCost& Cost, TMap<FMcpEClassId, double>& Memo);
/** A term per root from the choice; false when a term would pass the node budget. */
bool BuildTerm(const FMcpEGraph& Graph, FMcpEClassId Id, const TMap<FMcpEClassId, FMcpENode>& Choice, FMcpTerm& Out, int32& Budget);
/** The cheapest DAG by an answer-set program, started from Hint; bOutOptimal when the solver proved it, OutSlack the
 *  most its integer rounding of the costs can put the true optimum below the choice. */
bool SolveExact(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const FMcpNodeCost& Cost, const TMap<FMcpEClassId, FMcpENode>& Hint,
	double BudgetSeconds, TMap<FMcpEClassId, FMcpENode>& OutChoice, bool& bOutOptimal, double& OutSlack, FString& OutError);
} // namespace McpEGraphExtractDetail
