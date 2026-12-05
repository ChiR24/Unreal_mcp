// Copyright (c) 2025 EngineWire Contributors
//
// The material e-graph's cost model: pixel-shader instructions per operator, measured (calibrate_material_costs) or
// the defaults, with uniform math priced at zero because the preshader computes it.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"

namespace McpMaterialEGraph
{
FCostModel DefaultCosts()
{
	// Until calibrate_material_costs has measured this engine: one instruction per operator (SPIR-V and DXIL both
	// spend about one per arithmetic op on any width), shuffles and constants free, a texture sample dear.
	FCostModel Model;
	Model.Source = TEXT("default (not yet measured on this engine)");
	for (const FName& Op : {Add, Sub, Mul, Div, Min, Max, Lerp, Clamp, Sat, Abs, OneMinus, Sqrt, Floor, Ceil, Frac, Sin, Cos, Dot, Norm})
	{
		Model.Ops.Add(Op, 1.0);
	}
	Model.Ops.Add(PPow, 4.0); // compare, select, pow
	Model.Ops.Add(Mask, 0.0);
	Model.Ops.Add(Append, 0.0);
	Model.Ops.Add(SSwitch, 0.0);
	Model.Opaque.Add(TEXT("MaterialExpressionTextureSample"), 8.0);
	Model.Opaque.Add(TEXT("MaterialExpressionTextureSampleParameter2D"), 8.0);
	return Model;
}

FMcpNodeCost CostFunction(const FCostModel& Model)
{
	return [Model](const FMcpEGraph& Graph, const FMcpENode& Node) -> double
	{
		if (Node.IsNum() || Node.IsSym() || Node.Op == None)
		{
			return 0.0;
		}
		if (Node.Op == V2 || Node.Op == V3 || Node.Op == V4)
		{
			return Model.PerNode;
		}
		if (IsOpaqueOp(Node.Op))
		{
			const double* Known = Model.Opaque.Find(Node.Op.ToString().Mid(2));
			return (Known ? *Known : Model.DefaultOpaque) + Model.PerNode;
		}
		// Math over uniform inputs runs in the preshader, not the pixel shader.
		bool bUniform = true;
		for (FMcpEClassId Child : Node.Children)
		{
			bUniform &= (Graph.Data(Child).Flags & Uniform) != 0;
		}
		if (bUniform)
		{
			return Model.PerNode;
		}
		const double* Known = Model.Ops.Find(Node.Op);
		return (Known ? *Known : Model.DefaultOp) + Model.PerNode;
	};
}
} // namespace McpMaterialEGraph
