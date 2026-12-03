// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Optimize/McpLagrangeChoice.h"

// The pick's moves (McpLagrangeChoiceMoves.cpp), shared with the dual loop (McpLagrangeChoice.cpp).
namespace McpLagrangeChoice::Detail
{
// The problem with every use as a share of its budget, so one price step means the same in every budget.
struct FProblem
{
	const TArray<FGroup>& Groups;
	TArray<double> Scale;
	int32 K = 0;

	double Share(int32 G, int32 V, int32 Dim) const { return Groups[G].Variants[V].Use[Dim] * Scale[Dim]; }
};

/** Each budget's overrun as shares (0 within budget), summed. */
double Over(const TArray<double>& Use);
void Totals(const FProblem& P, const TArray<int32>& Pick, double& OutCost, TArray<double>& OutUse);
/** While over budget, the move taking the most overrun off per cost it adds; then, while one lowers the cost within
 *  every budget, the one saving most per share it adds. */
void RepairAndImprove(const FProblem& P, TArray<int32>& Pick);
/** Pairs of moves where neither alone helps, while one lowers the cost within every budget. */
void Exchange(const FProblem& P, TArray<int32>& Pick);
/** The exact best pick, by branch and bound over only the variants the bound leaves possible (McpLagrangeChoiceCore.cpp):
 *  at Prices, a variant whose priced cost exceeds its group's least by more than Pick's cost less Bound is in no cheaper
 *  pick. Pick improves in place; true when the search finished within its node limit, so Pick is optimal. */
bool Core(const FProblem& P, const TArray<double>& Prices, double Bound, TArray<int32>& Pick);
} // namespace McpLagrangeChoice::Detail
