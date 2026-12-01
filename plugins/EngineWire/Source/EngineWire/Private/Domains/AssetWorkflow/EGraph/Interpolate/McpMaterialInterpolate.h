// Copyright (c) 2025 EngineWire Contributors
//
// Moving per-pixel math to the vertex shader, which a shader compiler cannot do: the rasterizer interpolates each
// vertex output linearly (perspective-correct) across the triangle, so a value affine in interpolated attributes
// (texture coordinates, vertex colour) with coefficients uniform over the draw (constants, parameters, time) is the
// same whether computed per pixel or per vertex and interpolated. Such subgraphs of an extracted material (a panner,
// a rotator about a fixed centre, UV * tiling + offset, a lerp of vertex colour by a parameter) are routed through a
// Vertex Interpolator: the pixel shader then reads the interpolant instead of computing them.

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

namespace McpMaterialEGraph
{
struct FInterpolatePlan
{
	/** Classes of the extraction to compute per vertex (each through its own Vertex Interpolator). */
	TSet<FMcpEClassId> Classes;
	/** Interpolated float components the plan uses (custom interpolators are a scarce resource). */
	int32 Components = 0;
	/** Pixel-shader cost the plan saves, by the cost model (shared parts still needed per pixel stay counted). */
	double Saving = 0.0;
	/** Each affine class read per pixel that was weighed: operator, width, standalone saving, and whether it was taken. */
	TArray<FString> Considered;
};

/** The classes of Extraction worth interpolating: affine in interpolated attributes, used only by pixel inputs of the
 *  material (never by world position offset or customized UVs, which run per vertex already), each saving at least
 *  MinSaving of pixel cost, greedily by saving within MaxComponents. */
FInterpolatePlan PlanInterpolation(const FMcpIrGraph& Ir, const FMcpEGraph& Graph, const McpIrEGraph::FLowering& Lowering, const FMcpExtraction& Extraction,
	const FMcpNodeCost& Cost, int32 MaxComponents = 8, double MinSaving = 2.0);
} // namespace McpMaterialEGraph
