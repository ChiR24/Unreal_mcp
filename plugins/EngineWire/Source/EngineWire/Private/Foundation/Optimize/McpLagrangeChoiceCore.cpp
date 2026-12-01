// Copyright (c) 2025 EngineWire Contributors
//
// The exact search that ends McpLagrangeChoice::Solve (McpLagrangeChoiceDetail.h Core). For any pick within budget,
// cost >= sum over groups of (cost + prices . share) - sum of prices, the Lagrangian bound at those prices plus each
// group's excess over its least priced variant. So a variant whose excess alone passes the incumbent's gap is in no
// cheaper pick, and the groups left with one variant are settled. Depth-first branch and bound over the rest, fewest
// variants first, prunes a branch by that same bound and by the least use the unsettled groups can still take.

#include "Foundation/Optimize/McpLagrangeChoiceDetail.h"

namespace McpLagrangeChoice::Detail
{
namespace
{
constexpr int32 MaxNodes = 200000;

struct FSearch
{
	const FProblem& P;
	TArray<TArray<int32>> Open;     // per group, the variants left, least priced first
	TArray<TArray<double>> Priced;  // per group and variant: cost + prices . share
	TArray<int32> Order;            // groups, fewest open variants first
	TArray<TArray<double>> RestUse; // per depth, per budget: the least use the groups from there on can take
	TArray<double> RestPriced;      // per depth: their least priced cost summed
	double PriceSum = 0.0;
	double Best = 0.0;
	TArray<int32> BestPick, Pick;
	int32 Nodes = 0;

	void Run(int32 Depth, double Cost, double PricedSoFar, const TArray<double>& Use)
	{
		if (++Nodes > MaxNodes)
		{
			return;
		}
		if (Depth == Order.Num())
		{
			if (Cost < Best - 1e-12)
			{
				Best = Cost;
				BestPick = Pick;
			}
			return;
		}
		const int32 G = Order[Depth];
		TArray<double> Next;
		for (const int32 V : Open[G])
		{
			const double NewCost = Cost + P.Groups[G].Variants[V].Cost;
			if (NewCost >= Best - 1e-12 || PricedSoFar + Priced[G][V] + RestPriced[Depth + 1] - PriceSum >= Best - 1e-12)
			{
				continue;
			}
			Next = Use;
			bool bFits = true;
			for (int32 Dim = 0; bFits && Dim < P.K; ++Dim)
			{
				Next[Dim] += P.Share(G, V, Dim);
				bFits = Next[Dim] + RestUse[Depth + 1][Dim] <= 1.0 + 1e-12;
			}
			if (bFits)
			{
				Pick[G] = V;
				Run(Depth + 1, NewCost, PricedSoFar + Priced[G][V], Next);
			}
		}
	}
};
} // namespace

bool Core(const FProblem& P, const TArray<double>& Prices, double Bound, TArray<int32>& Pick)
{
	FSearch S{P};
	double Cost = 0.0;
	TArray<double> Use;
	Totals(P, Pick, Cost, Use);
	const double Gap = Cost - Bound;
	S.Best = Cost;
	S.BestPick = Pick;
	S.Pick = Pick;
	for (const double Price : Prices)
	{
		S.PriceSum += Price;
	}
	S.Open.SetNum(Pick.Num());
	S.Priced.SetNum(Pick.Num());
	TArray<double> Least;
	Least.Init(0.0, Pick.Num());
	for (int32 G = 0; G < Pick.Num(); ++G)
	{
		if (Pick[G] == INDEX_NONE)
		{
			continue; // a group with no variant takes no part
		}
		Least[G] = TNumericLimits<double>::Max();
		for (int32 V = 0; V < P.Groups[G].Variants.Num(); ++V)
		{
			double Value = P.Groups[G].Variants[V].Cost;
			for (int32 Dim = 0; Dim < P.K; ++Dim)
			{
				Value += Prices[Dim] * P.Share(G, V, Dim);
			}
			S.Priced[G].Add(Value);
			Least[G] = FMath::Min(Least[G], Value);
		}
		for (int32 V = 0; V < P.Groups[G].Variants.Num(); ++V)
		{
			if (S.Priced[G][V] - Least[G] < Gap - 1e-12 || V == Pick[G])
			{
				S.Open[G].Add(V);
			}
		}
		S.Open[G].Sort([&S, G](int32 A, int32 B) { return S.Priced[G][A] < S.Priced[G][B]; });
		if (S.Open[G].Num() > 1)
		{
			S.Order.Add(G); // a group left one variant is settled: it starts the search, not a level of it
		}
	}
	S.Order.StableSort([&S](int32 A, int32 B) { return S.Open[A].Num() < S.Open[B].Num(); });
	S.RestUse.SetNum(S.Order.Num() + 1);
	S.RestPriced.Init(0.0, S.Order.Num() + 1);
	S.RestUse.Last().Init(0.0, P.K);
	for (int32 Depth = S.Order.Num() - 1; Depth >= 0; --Depth)
	{
		const int32 G = S.Order[Depth];
		S.RestUse[Depth] = S.RestUse[Depth + 1];
		for (int32 Dim = 0; Dim < P.K; ++Dim)
		{
			double LeastUse = TNumericLimits<double>::Max();
			for (const int32 V : S.Open[G])
			{
				LeastUse = FMath::Min(LeastUse, P.Share(G, V, Dim));
			}
			S.RestUse[Depth][Dim] += LeastUse;
		}
		S.RestPriced[Depth] = S.RestPriced[Depth + 1] + Least[G];
	}
	TArray<double> Start;
	Start.Init(0.0, P.K);
	double Settled = 0.0, SettledPriced = 0.0;
	for (int32 G = 0; G < Pick.Num(); ++G)
	{
		if (S.Open[G].Num() == 1)
		{
			const int32 V = S.Open[G][0];
			S.Pick[G] = V;
			Settled += P.Groups[G].Variants[V].Cost;
			SettledPriced += S.Priced[G][V];
			for (int32 Dim = 0; Dim < P.K; ++Dim)
			{
				Start[Dim] += P.Share(G, V, Dim);
			}
		}
	}
	S.Run(0, Settled, SettledPriced, Start);
	Pick = S.BestPick;
	return S.Nodes <= MaxNodes;
}
} // namespace McpLagrangeChoice::Detail
