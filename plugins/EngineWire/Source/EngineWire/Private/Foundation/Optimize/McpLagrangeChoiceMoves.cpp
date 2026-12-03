// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Optimize/McpLagrangeChoiceDetail.h"

namespace McpLagrangeChoice::Detail
{
double Over(const TArray<double>& Use)
{
	double Sum = 0.0;
	for (const double Each : Use)
	{
		Sum += FMath::Max(0.0, Each - 1.0);
	}
	return Sum;
}

void Totals(const FProblem& P, const TArray<int32>& Pick, double& OutCost, TArray<double>& OutUse)
{
	OutCost = 0.0;
	OutUse.Init(0.0, P.K);
	for (int32 G = 0; G < Pick.Num(); ++G)
	{
		if (Pick[G] != INDEX_NONE)
		{
			OutCost += P.Groups[G].Variants[Pick[G]].Cost;
			for (int32 Dim = 0; Dim < P.K; ++Dim)
			{
				OutUse[Dim] += P.Share(G, Pick[G], Dim);
			}
		}
	}
}

// Moves one group at a time: while over budget, the move that takes the most overrun off per unit of cost it adds;
// then, while some move lowers the cost and keeps every budget, the one that saves the most per share it adds.
void RepairAndImprove(const FProblem& P, TArray<int32>& Pick)
{
	double Cost = 0.0;
	TArray<double> Use, After;
	Totals(P, Pick, Cost, Use);
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		for (;;)
		{
			const double OverNow = Over(Use);
			if (Pass == 0 && OverNow <= 0.0)
			{
				break;
			}
			int32 BestG = INDEX_NONE, BestV = INDEX_NONE;
			double BestScore = 0.0;
			for (int32 G = 0; G < Pick.Num(); ++G)
			{
				for (int32 V = 0; Pick[G] != INDEX_NONE && V < P.Groups[G].Variants.Num(); ++V)
				{
					if (V == Pick[G])
					{
						continue;
					}
					After = Use;
					double Added = 0.0;
					for (int32 Dim = 0; Dim < P.K; ++Dim)
					{
						const double Delta = P.Share(G, V, Dim) - P.Share(G, Pick[G], Dim);
						After[Dim] += Delta;
						Added += FMath::Max(0.0, Delta);
					}
					const double DeltaCost = P.Groups[G].Variants[V].Cost - P.Groups[G].Variants[Pick[G]].Cost;
					double Score = 0.0;
					if (Pass == 0)
					{
						const double Removed = OverNow - Over(After);
						Score = Removed > 1e-12 ? Removed / FMath::Max(DeltaCost, 1e-9) : 0.0;
					}
					else if (DeltaCost < -1e-12 && Over(After) <= 0.0)
					{
						Score = -DeltaCost / FMath::Max(Added, 1e-9);
					}
					if (Score > BestScore)
					{
						BestScore = Score;
						BestG = G;
						BestV = V;
					}
				}
			}
			if (BestG == INDEX_NONE)
			{
				break;
			}
			Pick[BestG] = BestV;
			Totals(P, Pick, Cost, Use);
		}
	}
}
// Two groups moved together where neither move alone helps: one takes a better variant, the other gives up the use it
// needs. The best such pair while one lowers the cost and keeps every budget. Every other variant of each group is a
// move; past MaxMoves, only the variants next to each pick (one mip either way).
void Exchange(const FProblem& P, TArray<int32>& Pick)
{
	constexpr int32 MaxMoves = 1500;
	constexpr int32 MaxPasses = 64;
	struct FMove { int32 G; int32 V; double Cost; TArray<double> Use; };
	double Cost = 0.0;
	TArray<double> Use;
	for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
	{
		Totals(P, Pick, Cost, Use);
		int32 All = 0;
		for (int32 G = 0; G < Pick.Num(); ++G)
		{
			All += Pick[G] != INDEX_NONE ? P.Groups[G].Variants.Num() - 1 : 0;
		}
		TArray<FMove> Moves;
		for (int32 G = 0; G < Pick.Num(); ++G)
		{
			for (int32 V = 0; Pick[G] != INDEX_NONE && V < P.Groups[G].Variants.Num(); ++V)
			{
				if (V == Pick[G] || (All > MaxMoves && FMath::Abs(V - Pick[G]) > 1))
				{
					continue;
				}
				FMove& Move = Moves.Add_GetRef({G, V, P.Groups[G].Variants[V].Cost - P.Groups[G].Variants[Pick[G]].Cost, {}});
				for (int32 Dim = 0; Dim < P.K; ++Dim)
				{
					Move.Use.Add(P.Share(G, V, Dim) - P.Share(G, Pick[G], Dim));
				}
			}
		}
		int32 BestA = INDEX_NONE, BestB = INDEX_NONE;
		double BestDelta = -1e-12;
		for (int32 A = 0; A < Moves.Num(); ++A)
		{
			for (int32 B = A + 1; B < Moves.Num(); ++B)
			{
				if (Moves[A].G == Moves[B].G || Moves[A].Cost + Moves[B].Cost >= BestDelta)
				{
					continue;
				}
				bool bFits = true;
				for (int32 Dim = 0; bFits && Dim < P.K; ++Dim)
				{
					bFits = Use[Dim] + Moves[A].Use[Dim] + Moves[B].Use[Dim] <= 1.0 + 1e-12;
				}
				if (bFits)
				{
					BestDelta = Moves[A].Cost + Moves[B].Cost;
					BestA = A;
					BestB = B;
				}
			}
		}
		if (BestA == INDEX_NONE)
		{
			return;
		}
		Pick[Moves[BestA].G] = Moves[BestA].V;
		Pick[Moves[BestB].G] = Moves[BestB].V;
		RepairAndImprove(P, Pick);
	}
}
} // namespace McpLagrangeChoice::Detail
