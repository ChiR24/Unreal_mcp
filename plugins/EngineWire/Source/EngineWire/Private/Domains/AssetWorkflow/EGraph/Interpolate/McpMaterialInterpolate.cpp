// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/EGraph/Interpolate/McpMaterialInterpolate.h"

#include "Domains/AssetWorkflow/EGraph/Interpolate/McpMaterialInterpolatePlanner.h"

namespace McpMaterialEGraph
{
FInterpolatePlan PlanInterpolation(const FMcpIrGraph& Ir, const FMcpEGraph& Graph, const McpIrEGraph::FLowering& Lowering, const FMcpExtraction& Extraction,
	const FMcpNodeCost& Cost, int32 MaxComponents, double MinSaving)
{
	FInterpolatePlan Plan;
	Interpolation::FPlanner Planner(Ir, Graph, Lowering, Extraction, Cost);
	// What runs per vertex already (and so must not read an interpolant), and the roots read per pixel.
	TArray<FMcpEClassId> Todo;
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		(Consumer.Node == TEXT("Material") && Interpolation::IsVertexInput(Consumer.Pin) ? Todo : Planner.PixelRoots).Add(Graph.Find(Consumer.Class));
	}
	while (Todo.Num() > 0)
	{
		const FMcpEClassId Class = Graph.Find(Todo.Pop());
		const FMcpENode* Node = Planner.Chosen(Class);
		if (Node && !Planner.VertexSide.Contains(Class))
		{
			Planner.VertexSide.Add(Class);
			Todo.Append(Node->Children);
		}
	}
	// Candidates: affine classes read per pixel, not leaves themselves (an attribute alone is an interpolant already).
	TArray<TPair<double, FMcpEClassId>> Candidates;
	const double Whole = Planner.PixelCost({});
	for (const TPair<FMcpEClassId, FMcpENode>& Item : Extraction.Choice)
	{
		const FMcpEClassId Class = Graph.Find(Item.Key);
		const int32 Width = Graph.Data(Class).Width;
		if (Planner.VertexSide.Contains(Class) || Planner.Vary(Class) != Interpolation::EVary::Affine || !Planner.Computes(Class))
		{
			continue;
		}
		const double Alone = Whole - Planner.PixelCost({Class});
		Plan.Considered.Add(FString::Printf(TEXT("e%d %s width %d saves %.2f"), Class, *Item.Value.Op.ToString(), Width, Alone));
		if (Alone >= MinSaving && Width >= 1 && Width <= 4)
		{
			Candidates.Add({Alone, Class});
		}
	}
	Candidates.Sort([](const TPair<double, FMcpEClassId>& A, const TPair<double, FMcpEClassId>& B) { return A.Key > B.Key; });
	double Current = Whole;
	for (const TPair<double, FMcpEClassId>& Candidate : Candidates)
	{
		const int32 Width = Graph.Data(Candidate.Value).Width;
		if (Plan.Components + Width > MaxComponents)
		{
			continue;
		}
		TSet<FMcpEClassId> Tried = Plan.Classes;
		Tried.Add(Candidate.Value);
		const double After = Planner.PixelCost(Tried);
		if (Current - After >= MinSaving)
		{
			Plan.Classes = MoveTemp(Tried);
			Plan.Components += Width;
			Current = After;
		}
	}
	Plan.Saving = Whole - Current;
	return Plan;
}
} // namespace McpMaterialEGraph
