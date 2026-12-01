// Copyright (c) 2025 EngineWire Contributors
//
// What the material e-graph tools share on live assets: the calibrated cost table, expression output widths read from
// the live expressions, compiled shader statistics, saturation limits from a request, and the simplify pipeline.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/AssetWorkflow/EGraph/Interpolate/McpMaterialInterpolate.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Materials/Material.h"
#include "UObject/StrongObjectPtr.h"

class IMcpGraphIrAdapter;

namespace McpMaterialEGraph
{
/** Saved/EngineWire/material-op-costs.json. */
FString CostFile();
/** The shader format this editor compiles materials for. */
FString PlatformName();
/** The calibrated model for this shader platform, or the defaults. */
FCostModel LoadCosts();
/** Width of an expression output: its mask when it has one, else the type the expression says it returns. */
FWidthOf LiveWidths(UObject& Asset);

struct FStats
{
	bool bCompiled = false;
	int32 Pixel = 0;
	int32 Vertex = 0;
	int32 Samplers = 0;
	int32 PixelSamples = 0;
	int32 VertexSamples = 0;
	TArray<FString> Errors;
};

/** Compiles Material for this editor's shader platform and reads its statistics and errors. */
FStats Measure(UMaterial& Material);
TSharedPtr<FJsonObject> StatsJson(const FStats& Stats);

/** maxIterations, maxNodes and maxSeconds of a request, clamped to the tool schema's bounds. */
FMcpRunnerLimits LimitsFrom(const TSharedPtr<FJsonObject>& Payload, int32 DefaultIterations, int32 DefaultNodes, double DefaultSeconds);

bool ParseMode(const FString& Text, EMcpExtractMode& Out);
TArray<TSharedPtr<FJsonValue>> AppliedJson(const FMcpRunReport& Report);
/** The value each wired material output computes, before and after, as e-graph terms (cut when long). */
TArray<TSharedPtr<FJsonValue>> OutputsJson(const McpIrEGraph::FLowering& Lowering, const FMcpExtraction& Extraction, const FMcpExtraction& Original);
/** The term the material computes now: extraction over the e-graph as lowered, before any rule ran. */
FMcpExtraction ExtractAsIs(const FMcpEGraph& Lowered, const TArray<FMcpEClassId>& Roots, const FMcpNodeCost& Cost);

struct FSimplifyResult
{
	FString Error, Code;
	McpIrEGraph::FLowering Lowering;
	FMcpRunReport Report;
	FMcpExtraction Extraction, Before;
	/** The material as the shader compiler emits it (saturated under CompilerRules only): the baseline. */
	FMcpExtraction Compiled;
	TArray<FMcpIrOp> Ops;
	McpIrEGraph::FWriteStats Write;
	FCostModel Costs;
	int32 IrNodesBefore = 0;
	FInterpolatePlan Interpolation;
};

/** Export, lower, saturate, extract and write: the ops that make Asset compute the cheapest equivalent graph. */
bool Simplify(UObject& Asset, const IMcpGraphIrAdapter& Adapter, const TSharedPtr<FJsonObject>& Payload, FMcpEGraph& Graph, FSimplifyResult& Out);
/** The ops applied to a transient twin of the material, held against garbage collection; null with why when they do not apply. */
TStrongObjectPtr<UMaterial> Twin(UMaterial& Material, const IMcpGraphIrAdapter& Adapter, const TArray<FMcpIrOp>& Ops, FString& OutError);
} // namespace McpMaterialEGraph
