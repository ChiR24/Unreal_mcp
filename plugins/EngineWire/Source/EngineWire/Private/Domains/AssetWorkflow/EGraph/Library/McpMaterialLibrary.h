// Copyright (c) 2025 EngineWire Contributors
//
// Library learning over materials (suggest_material_functions): the e-graph a set of materials is read into, and the
// options McpLearnLibrary runs with for the material language.

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEquivalence.h"
#include "McpEGraphBabble.h"

namespace McpMaterialEGraph
{
struct FLearned
{
	FMcpEGraph Graph{&Analysis()};
	TArray<FRead> Reads;
	FMcpRunReport Report;
	TArray<FString> Skipped;
	/** The material (index into Reads) of each root the library was learned over. */
	TArray<int32> RootMaterial;
	FMcpLibResult Library;
};

/** The options for materials: a function's inputs are values of known width, it holds a constant or a name of its own,
 *  bodies are simplified under the material rules, and the corpus is costed as graphs. */
FMcpLibOptions MaterialLibraryOptions();

/** Reads the materials into one e-graph (parameter defaults left out), saturates it, and learns a library over every
 *  value the materials compute. False with Error when no material has a wired output or learning failed. */
bool LearnMaterialFunctions(const TArray<UMaterial*>& Materials, const FMcpLibOptions& Options, const FMcpRunnerLimits& Limits, FLearned& Out, FString& Error);
} // namespace McpMaterialEGraph
