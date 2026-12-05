// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

// Gathering allocate_budgets' textures, materials and slot groups (McpBudgetAllocateGather.cpp), shared with the
// variants that add uses to the same problem (McpBudgetAllocateGroups.cpp).
namespace McpBudgetAllocate
{
/** What gathering keeps between components: each texture's and material's index, the textures with no built data, and
 *  each mesh's surface. */
struct FGathering
{
	TMap<UTexture2D*, int32> TextureAt;
	TSet<UTexture2D*> Unbuilt;
	TMap<const UMaterialInterface*, int32> MaterialAt;
	TMap<const UStaticMesh*, FSurface> Surfaces;
};
/** The indices of a problem already gathered. */
FGathering IndexOf(const FProblem& Problem);
/** The material's entry in Problem.Materials, added with its built textures the first time. */
int32 MaterialOf(FGathering& Gathering, FProblem& Problem, UMaterialInterface& Material);
/** The surface a component's slot covers (with views, what they see of it) and what it wants there (FUse::Needs);
 *  false when the slot has no UV data. */
bool SlotSurface(FGathering& Gathering, FSight& Sight, const UStaticMeshComponent& Component, int32 Slot, double& OutArea, TArray<FVector2f>& OutNeeds);
/** A use of each texture the material (Problem.Materials[MaterialAt]) samples on the slot, tagged with its group and
 *  candidate. */
void AddUses(FProblem& Problem, const UStaticMeshComponent& Component, int32 Slot, int32 MaterialAt, double Area, const TArray<FVector2f>& Needs, int32 Group, int32 Candidate);
} // namespace McpBudgetAllocate
