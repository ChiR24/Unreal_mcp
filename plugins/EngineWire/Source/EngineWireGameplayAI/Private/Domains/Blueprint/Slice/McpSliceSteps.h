// Copyright (c) 2025 EngineWire Contributors
// build_graph steps as the slice recipe writes them (McpBPRecipeSteps.h).
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeSteps.h"

namespace McpSlice {
// The director's event graph: BeginPlay starts a 0.1 s looping timer on SliceTick, which steps the director at the
// player pawn, announces the win, and loses at the time limit (McpSliceGraph.cpp).
TArray<TSharedPtr<FJsonValue>> EventGraph();
} // namespace McpSlice
