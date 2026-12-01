// Copyright (c) 2025 EngineWire Contributors
// A small writer over McpRecipeSteps for the combat feel's graphs: generated node ids, pure calls whose inputs are
// either pin references ("$id.Pin", linked) or literal defaults, and exec flow kept as the list of open exec outputs
// that the next node joins.
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/Combat/Feel/McpFeel.h"

namespace McpFeel {
// CombatStep(Input), McpFeel::Step in nodes (McpFeelStep.cpp).
McpRecipeSteps::FSteps StepFunction(const FSpec &Spec);
// BeginPlay starts a 1/60 s looping timer on CombatTick, which steps the moveset with the pending input and shakes
// Camera (a component variable; none when empty) by the trauma (McpFeelGraph.cpp).
TArray<TSharedPtr<FJsonValue>> EventGraph(const FString &Camera);
} // namespace McpFeel
