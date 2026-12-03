// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A multiple-choice knapsack over several budgets at once, by Lagrangian dual decomposition (Foundation/Optimize): from
// groups of variants, exactly one variant per group, the pick of least summed cost whose summed use stays within every
// budget (system_control allocate_budgets: a quality variant per texture under the manifest's memory budgets). Each budget
// gets a price; at given prices every group chooses alone (its variant of least cost plus priced use), so a level of
// thousands of assets costs a sort each round. Projected subgradient steps move the prices toward the dual optimum,
// whose value bounds every pick's cost from below, and each round's choice is repaired to fit and then improved
// greedily, then by pairs of moves. Last, the bound fixes every variant no cheaper pick can hold (reduced-cost fixing)
// and branch and bound searches what is left (the core, after Pisinger's core for the multiple-choice knapsack): it
// usually proves the pick optimal; when its node limit stops it, the reply's gap (pick less bound) says how far from
// optimal the pick can be.
namespace McpLagrangeChoice
{
struct FVariant
{
	double Cost = 0.0;
	/** Its use of each budget, in the budgets' order. */
	TArray<double> Use;
};

struct FGroup
{
	TArray<FVariant> Variants;
};

struct FResult
{
	/** Per group, the variant picked. */
	TArray<int32> Pick;
	double Cost = 0.0;
	TArray<double> Use;
	/** Each budget's final price, per unit of use. */
	TArray<double> Prices;
	/** No pick can cost less than this. */
	double LowerBound = 0.0;
	int32 Rounds = 0;
	/** The pick is proven optimal (the exact search over what the bound left open finished): LowerBound is its cost. */
	bool bOptimal = false;
	/** False when even every group's least use of some budget exceeds it: Pick is then the least use found. */
	bool bFeasible = false;
};

/** The least-cost pick within Budgets. Every variant's Use has one entry per budget; a group with no variant is skipped
 *  (its pick is INDEX_NONE). */
FResult Solve(const TArray<FGroup>& Groups, const TArray<double>& Budgets, int32 MaxRounds = 300);
} // namespace McpLagrangeChoice
