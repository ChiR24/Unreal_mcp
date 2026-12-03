// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Optimize/McpLagrangeChoice.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

namespace McpLagrangeChoiceTestDetail
{
// The true optimum by trying every pick (small instances only); max when nothing fits.
double BruteForce(const TArray<McpLagrangeChoice::FGroup>& Groups, const TArray<double>& Budgets)
{
	double Best = TNumericLimits<double>::Max();
	TArray<int32> Pick;
	Pick.Init(0, Groups.Num());
	for (;;)
	{
		double Cost = 0.0;
		TArray<double> Use;
		Use.Init(0.0, Budgets.Num());
		for (int32 G = 0; G < Groups.Num(); ++G)
		{
			Cost += Groups[G].Variants[Pick[G]].Cost;
			for (int32 Dim = 0; Dim < Budgets.Num(); ++Dim)
			{
				Use[Dim] += Groups[G].Variants[Pick[G]].Use[Dim];
			}
		}
		bool bFits = true;
		for (int32 Dim = 0; Dim < Budgets.Num(); ++Dim)
		{
			bFits &= Use[Dim] <= Budgets[Dim] + 1e-9;
		}
		Best = bFits ? FMath::Min(Best, Cost) : Best;
		int32 At = 0;
		while (At < Groups.Num() && ++Pick[At] == Groups[At].Variants.Num())
		{
			Pick[At++] = 0;
		}
		if (At == Groups.Num())
		{
			return Best;
		}
	}
}
} // namespace McpLagrangeChoiceTestDetail

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLagrangeChoiceTest, "EngineWire.Foundation.Optimize.LagrangeChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLagrangeChoiceTest::RunTest(const FString&)
{
	using McpLagrangeChoice::FGroup;
	using McpLagrangeChoice::FResult;
	// Random instances shaped like texture mips: each step down quarters the use and costs more the further it goes.
	FRandomStream Rng(31);
	int32 Optimal = 0, Proven = 0, Instances = 0;
	double WorstGap = 0.0;
	for (int32 Case = 0; Case < 40; ++Case)
	{
		const int32 K = 1 + Case % 2;
		TArray<FGroup> Groups;
		double Full = 0.0;
		for (int32 G = 0; G < 6; ++G)
		{
			FGroup& Group = Groups.AddDefaulted_GetRef();
			const double Size = Rng.FRandRange(1.0, 16.0), Weight = Rng.FRandRange(0.1, 5.0), Need = Rng.FRandRange(0.2, 1.0);
			Full += Size;
			for (int32 Drop = 0; Drop < 4; ++Drop)
			{
				const double Kept = 1.0 / (1 << Drop);
				McpLagrangeChoice::FVariant& Variant = Group.Variants.AddDefaulted_GetRef();
				Variant.Cost = Weight * FMath::Max(0.0, 1.0 - FMath::Square(Kept / Need));
				Variant.Use.Add(Size * Kept * Kept);
				if (K == 2)
				{
					Variant.Use.Add(Rng.FRandRange(0.5, 2.0) * Kept);
				}
			}
		}
		TArray<double> Budgets = {Full * Rng.FRandRange(0.15, 0.6)};
		if (K == 2)
		{
			Budgets.Add(3.0);
		}
		const double Truth = McpLagrangeChoiceTestDetail::BruteForce(Groups, Budgets);
		const FResult Got = McpLagrangeChoice::Solve(Groups, Budgets);
		if (Truth == TNumericLimits<double>::Max())
		{
			TestFalse(TEXT("an instance nothing fits is reported unfeasible"), Got.bFeasible);
			continue;
		}
		++Instances;
		TestTrue(FString::Printf(TEXT("case %d fits"), Case), Got.bFeasible);
		TestTrue(FString::Printf(TEXT("case %d: the bound is below the optimum"), Case), Got.LowerBound <= Truth + 1e-6);
		TestTrue(FString::Printf(TEXT("case %d: no better than the optimum"), Case), Got.Cost >= Truth - 1e-6);
		Optimal += Got.Cost <= Truth + 1e-6 ? 1 : 0;
		Proven += Got.bOptimal ? 1 : 0;
		TestTrue(FString::Printf(TEXT("case %d: a pick proven optimal is"), Case), !Got.bOptimal || Got.Cost <= Truth + 1e-6);
		WorstGap = FMath::Max(WorstGap, (Got.Cost - Truth) / FMath::Max(Truth, 1e-6));
	}
	AddInfo(FString::Printf(TEXT("optimal on %d of %d instances (%d proven), worst %.1f%% over"), Optimal, Instances, Proven, WorstGap * 100.0));
	// Instances this small leave the exact search little to do: every pick is the optimum, and proven so.
	TestEqual(TEXT("optimal on every instance"), Optimal, Instances);
	TestEqual(TEXT("each proven optimal"), Proven, Instances);
	return true;
}
#endif
