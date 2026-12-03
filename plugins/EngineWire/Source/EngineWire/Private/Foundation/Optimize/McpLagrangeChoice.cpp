// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Optimize/McpLagrangeChoice.h"
#include "Foundation/Optimize/McpLagrangeChoiceDetail.h"

namespace McpLagrangeChoice
{
FResult Solve(const TArray<FGroup>& Groups, const TArray<double>& Budgets, int32 MaxRounds)
{
	using namespace Detail;
	FProblem P{Groups};
	P.K = Budgets.Num();
	for (const double Budget : Budgets)
	{
		P.Scale.Add(1.0 / FMath::Max(Budget, 1e-9));
	}
	FResult Out;
	Out.Prices.Init(0.0, P.K);
	Out.Pick.Init(INDEX_NONE, Groups.Num());
	double BestCost = TNumericLimits<double>::Max();
	double Bound = -TNumericLimits<double>::Max();
	double Step = 2.0;
	int32 Stalled = 0;
	TArray<double> Prices = Out.Prices, BoundPrices = Out.Prices, Use;
	for (Out.Rounds = 1; Out.Rounds <= MaxRounds; ++Out.Rounds)
	{
		// Each group alone, at these prices: the dual function's value and its subgradient (each budget's use less one).
		TArray<int32> Pick;
		Pick.Init(INDEX_NONE, Groups.Num());
		double Dual = 0.0;
		for (int32 G = 0; G < Groups.Num(); ++G)
		{
			double Least = TNumericLimits<double>::Max();
			for (int32 V = 0; V < Groups[G].Variants.Num(); ++V)
			{
				double Priced = Groups[G].Variants[V].Cost;
				for (int32 Dim = 0; Dim < P.K; ++Dim)
				{
					Priced += Prices[Dim] * P.Share(G, V, Dim);
				}
				if (Priced < Least)
				{
					Least = Priced;
					Pick[G] = V;
				}
			}
			Dual += Pick[G] != INDEX_NONE ? Least : 0.0;
		}
		double Cost = 0.0, Norm = 0.0;
		Totals(P, Pick, Cost, Use);
		TArray<double> Gradient;
		for (int32 Dim = 0; Dim < P.K; ++Dim)
		{
			Dual -= Prices[Dim];
			Gradient.Add(Use[Dim] - 1.0);
			Norm += FMath::Square(Gradient[Dim]);
		}
		Stalled = Dual > Bound + 1e-12 ? 0 : Stalled + 1;
		if (Dual > Bound)
		{
			Bound = Dual;
			BoundPrices = Prices;
		}
		RepairAndImprove(P, Pick);
		Totals(P, Pick, Cost, Use);
		if (Over(Use) <= 0.0 && Cost < BestCost)
		{
			BestCost = Cost;
			Out.Pick = Pick;
		}
		else if (BestCost == TNumericLimits<double>::Max() && (Out.Rounds == 1 || Over(Use) < Over(Out.Use)))
		{
			Out.Pick = Pick;
			Out.Use = Use;
		}
		if (BestCost - Bound <= 1e-9 * FMath::Max(1.0, FMath::Abs(BestCost)) || Norm <= 0.0)
		{
			break;
		}
		if (Stalled >= 15)
		{
			Step *= 0.5;
			Stalled = 0;
		}
		// Polyak's step toward the best pick's cost (or, before one fits, a little past the bound).
		const double Target = BestCost < TNumericLimits<double>::Max() ? BestCost : Bound + FMath::Max(1.0, FMath::Abs(Bound)) * 0.05;
		const double Length = Step * FMath::Max(Target - Dual, 1e-9) / FMath::Max(Norm, 1e-12);
		for (int32 Dim = 0; Dim < P.K; ++Dim)
		{
			Prices[Dim] = FMath::Max(0.0, Prices[Dim] + Length * Gradient[Dim]);
		}
		if (Step < 1e-6)
		{
			break;
		}
	}
	Out.Rounds = FMath::Min(Out.Rounds, MaxRounds);
	if (BestCost < TNumericLimits<double>::Max())
	{
		Exchange(P, Out.Pick);
		Out.bOptimal = Core(P, BoundPrices, Bound, Out.Pick);
	}
	Totals(P, Out.Pick, Out.Cost, Out.Use);
	Out.bFeasible = Over(Out.Use) <= 0.0;
	Out.LowerBound = Out.bOptimal ? Out.Cost : FMath::Min(Bound, Out.Cost);
	for (int32 Dim = 0; Dim < P.K; ++Dim)
	{
		Out.Use[Dim] /= P.Scale[Dim];
		Out.Prices[Dim] = Prices[Dim] * P.Scale[Dim];
	}
	return Out;
}
} // namespace McpLagrangeChoice
