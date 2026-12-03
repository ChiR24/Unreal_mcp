// Copyright (c) 2025 EngineWire Contributors
//
// The CAD decompiler (Public/McpEGraphCad.h): saturate the instance set under the CAD rules, extract the smallest
// program by AST size (egg's tree extraction, as Szalinski does), evaluate it and measure it against the input.

#include "McpEGraphCad.h"

#include "Core/EGraph/Cad/McpEGraphCadDetail.h"

namespace
{
// For each instance of From, the nearest instance of To with the same mesh: the largest such distance, and the rotation
// and scale difference to that nearest one. Count mismatches per mesh are an error of their own.
void Nearest(TConstArrayView<FMcpCadInstance> From, TConstArrayView<FMcpCadInstance> To, FMcpCadResult& Out)
{
	for (const FMcpCadInstance& A : From)
	{
		const FMcpCadInstance* Best = nullptr;
		double BestDistance = TNumericLimits<double>::Max();
		for (const FMcpCadInstance& B : To)
		{
			const double D = A.Mesh == B.Mesh ? FVector::Dist(A.Position, B.Position) : TNumericLimits<double>::Max();
			if (D < BestDistance)
			{
				BestDistance = D;
				Best = &B;
			}
		}
		if (!Best)
		{
			Out.MaxPositionError = TNumericLimits<double>::Max();
			continue;
		}
		Out.MaxPositionError = FMath::Max(Out.MaxPositionError, BestDistance);
		Out.MaxRotationError = FMath::Max(Out.MaxRotationError, McpEGraphCadDetail::AngleBetween(A.Rotation, Best->Rotation));
		Out.MaxScaleError = FMath::Max(Out.MaxScaleError, (A.Scale - Best->Scale).GetAbsMax());
	}
}
} // namespace

FMcpCadResult McpCadDecompile(TConstArrayView<FMcpCadInstance> Instances, const FMcpCadOptions& Options)
{
	FMcpCadResult Out;
	if (Instances.Num() == 0)
	{
		Out.Error = TEXT("no instances");
		return Out;
	}
	Out.Input = McpCadTerm(Instances);
	Out.SizeBefore = Out.Input.Size();
	FMcpEGraph Graph;
	const FMcpEClassId Root = Graph.AddTerm(Out.Input);
	Graph.Rebuild();
	Out.Report = McpRunEqualitySaturation(Graph, McpCadRules(Options), Options.Limits);
	const FMcpEClassId Roots[] = {Root};
	const FMcpExtraction Best = McpExtract(Graph, Roots, McpAstSizeCost(), EMcpExtractMode::Tree);
	if (!Best.bOk || Best.Terms.Num() != 1)
	{
		Out.Error = Best.Error.IsEmpty() ? TEXT("extraction gave no program") : Best.Error;
		return Out;
	}
	Out.Program = Best.Terms[0];
	Out.SizeAfter = Out.Program.Size();
	TArray<FMcpCadInstance> Placed;
	if (!McpCadEvaluate(Out.Program, Placed, Out.Error))
	{
		return Out;
	}
	Out.InstancesOut = Placed.Num();
	TMap<FName, int32> Counts;
	for (const FMcpCadInstance& Instance : Instances)
	{
		++Counts.FindOrAdd(Instance.Mesh);
	}
	for (const FMcpCadInstance& Instance : Placed)
	{
		--Counts.FindOrAdd(Instance.Mesh);
	}
	for (const TPair<FName, int32>& Count : Counts)
	{
		if (Count.Value != 0)
		{
			Out.Error = FString::Printf(TEXT("the program places %d %s %s than the input"), FMath::Abs(Count.Value), *Count.Key.ToString(),
				Count.Value > 0 ? TEXT("fewer") : TEXT("more"));
			return Out;
		}
	}
	// Both ways: the positions' Hausdorff distance, so a program that doubles one instance and drops another is seen.
	Nearest(Instances, Placed, Out);
	Nearest(Placed, Instances, Out);
	Out.bOk = true;
	return Out;
}
