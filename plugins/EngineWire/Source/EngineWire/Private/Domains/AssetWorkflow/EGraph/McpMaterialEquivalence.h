// Copyright (c) 2025 EngineWire Contributors
//
// Reading materials for find_equivalent_materials: their shader settings, their lowering into one shared e-graph, and
// grouping them by the classes their outputs land in.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

class UMaterial;

namespace McpMaterialEGraph
{
struct FRead
{
	UMaterial* Material = nullptr;
	McpIrEGraph::FLowering Lowering;
	FString Settings;
	FString Signature;
};

/** The material settings the shader depends on, as text. */
FString ShaderSettings(UMaterial& Material);
/** The canonical classes of a material's outputs plus its settings: equal signatures compute the same shaders. */
FString SignatureOf(const FMcpEGraph& Graph, const FRead& Read);
/** Groups of two or more materials with one signature; OutDuplicates counts the shader maps merging would save. */
TArray<TSharedPtr<FJsonValue>> Groups(const FMcpEGraph& Graph, TArray<FRead>& Reads, int32& OutDuplicates);
/** The materials a request names (assetPaths, or a folder: at most its limit, OutNotRead counting the folder's rest). */
bool Collect(const TSharedPtr<FJsonObject>& Payload, TArray<UMaterial*>& Out, FString& OutError, int32& OutNotRead);
/** materialsNotRead and truncated on a reply, when a folder held more materials than its limit. */
void ReportNotRead(const TSharedPtr<FJsonObject>& Out, int32 NotRead);
/** Lowers every material into Graph and saturates it; false with an error. */
bool ReadAll(const TArray<UMaterial*>& Materials, const FLowerOptions& Options, const FMcpRunnerLimits& Limits, FMcpEGraph& Graph,
	TArray<FRead>& Out, FMcpRunReport& OutReport, TArray<FString>& OutSkipped);
} // namespace McpMaterialEGraph
