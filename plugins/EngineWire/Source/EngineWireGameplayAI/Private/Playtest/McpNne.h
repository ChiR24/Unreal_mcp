// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "NNERuntimeRunSync.h"
#include "Playtest/McpPlaytest.h"

// One NNE runtime tried on a model: whether it takes the model, and when it ran, its outputs and time per run.
namespace McpPlaytest
{
struct FTry
{
	FString Runtime;
	FString Kind;
	bool bTakes = false;
	bool bRan = false;
	FString Error;
	TArray<TArray<float>> Outputs;
	double Ms = 0.0;
	bool bFinite = true;
	TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
};

/** Runs Instance Runs times on inputs of Batch for each variable dimension, filled from Given (repeated) or a fixed
 *  ramp; the shapes, outputs and time into Try. */
void RunModel(UE::NNE::IModelInstanceRunSync& Instance, uint32 Batch, const TArray<float>& Given, int32 Runs, FTry& Try);
} // namespace McpPlaytest
