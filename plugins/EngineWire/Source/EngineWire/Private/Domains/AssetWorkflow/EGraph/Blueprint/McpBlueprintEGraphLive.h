// Copyright (c) 2025 EngineWire Contributors
//
// The Blueprint e-graph on live assets: one graph's simplification, the transient twin the ops are checked on, and the
// run check that calls a function graph before and after on the same inputs.

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraph.h"
#include "Engine/Blueprint.h"
#include "UObject/StrongObjectPtr.h"

class IMcpGraphIrAdapter;

namespace McpBlueprintEGraph
{
struct FGraphResult
{
	FString Graph;
	FBlueprintLowering Lowering;
	FMcpRunReport Report;
	FMcpExtraction Before, After;
	TArray<FMcpIrOp> Ops;
	McpIrEGraph::FWriteStats Write;
	bool bFastMath = false;
	FString Error;
};

/** Lower, saturate, extract and write one graph of Document. */
bool SimplifyGraph(const FMcpIrDocument& Document, const FString& GraphName, const FRuleOptions& Rules, const FMcpRunnerLimits& Limits,
	EMcpExtractMode Mode, double ExtractSeconds, FGraphResult& Out);

/** True when Blueprint's function graph Function can be called on a class default object with values made up here:
 *  every parameter a double, float, int32 or bool, passed by value or returned, and every node pure but the entry, the
 *  result and reroutes. OutWhy says why not. */
bool IsRunnable(const UBlueprint& Blueprint, FName Function, FString& OutWhy);

struct FRunCheck
{
	int32 Samples = 0;
	int32 Mismatches = 0;
	FString FirstMismatch;
};

/** Calls Function on both classes' default objects with the same inputs (edge values, then a seeded stream) and compares
 *  every output: bit for bit, or within 1e-9 relative for doubles when bTolerant (fast math). Both are twins' classes
 *  (Twin), never the asset's own, whose defaults a save would keep. */
FRunCheck CompareFunction(UClass& Before, UClass& After, FName Function, int32 Samples, bool bTolerant);

/** The ops applied to a transient copy of the Blueprint (compiled by the apply, also with no ops), held against garbage
 *  collection; null with why when they do not apply. */
TStrongObjectPtr<UBlueprint> Twin(UBlueprint& Blueprint, const IMcpGraphIrAdapter& Adapter, const TArray<FMcpIrOp>& Ops, FString& OutError);
} // namespace McpBlueprintEGraph
