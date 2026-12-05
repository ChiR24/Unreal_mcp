// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

// allocate_budgets' reply rows (McpBudgetAllocateReply.cpp).
namespace McpBudgetAllocate
{
/** The surface every use covers, so a loss reads as the octaves an average square metre lost. */
double WantedArea(const FProblem& Problem);
/** A plan's bytes, losses, the assets it reduces, and each budget's limit, use and price. */
TSharedPtr<FJsonObject> PlanJson(const FProblem& Problem, const FPlan& Plan, double Wanted);
/** Each view: its name, where it is, and the texels a metre its pixels resolve a metre away. */
TArray<TSharedPtr<FJsonValue>> ViewsJson(const TArray<FView>& Views);
/** The textures and meshes Plan changes, largest saving first, at most Limit. */
TArray<TSharedPtr<FJsonValue>> Changes(const FProblem& Problem, const FPlan& Plan, int32 Limit);
/** The slot groups Plan gives a variant material: mesh, slot, components, from and to, and the swap's rendered loss. */
TArray<TSharedPtr<FJsonValue>> SwapsJson(const FProblem& Problem, const FPlan& Plan, int32 Limit);
} // namespace McpBudgetAllocate
