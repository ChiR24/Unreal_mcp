// Copyright (c) 2025 EngineWire Contributors
//
// Variant materials for allocate_budgets (McpBudgetAllocate.h): a slot group may draw another material the level already
// draws in place of its own. Swapping a slot's material is a rewrite true of the engine: the streamer keeps a texture's
// mips for the materials the level's components draw, so once no drawn material samples a texture the level holds no
// reference to it (a cooked game does not load it; the editor's streamer drops it to the mips it never streams out),
// and a variant whose textures the level already draws adds no bytes. What it costs is how the picture changes, which
// only a render shows: each swap's loss is rendered on the views (McpBudgetAllocateMeasure), so variants come with
// measure. A variant renders the same way as the material it replaces (blend mode, shading model, sidedness), is seen by
// the views, and is offered only to a group the views see; those sampling the most identical images come first (a copy
// of a material or of its textures, as repeated imports leave), then those sharing its base material, then the most
// seen. Each variant's textures get the uses they would have on the group's surface, so a drop's loss follows the picks.

#include "Domains/Performance/Allocate/McpBudgetAllocateGather.h"

#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"

namespace McpBudgetAllocate
{
void AddVariants(FSight& Sight, FProblem& Problem, int32 MaxVariants)
{
	FGathering Gathering = IndexOf(Problem);
	for (int32 At = 0; At < Problem.Groups.Num(); ++At)
	{
		FSlotGroup& Group = Problem.Groups[At];
		const FMaterial& Own = Problem.Materials[Group.Candidates[0]];
		const UMaterialInterface* OwnMaterial = Own.Material.Get();
		if (!OwnMaterial || Group.SeenM2 <= 0.0 || MaxVariants <= 0)
		{
			continue;
		}
		const UMaterial* OwnBase = OwnMaterial->GetMaterial();
		TArray<int32> Ranked;
		for (int32 Other = 0; Other < Problem.Materials.Num(); ++Other)
		{
			const FMaterial& Entry = Problem.Materials[Other];
			if (Other != Group.Candidates[0] && Entry.Material.IsValid() && Entry.SeenM2 > 0.0 && Entry.Blend == Own.Blend && Entry.Shading == Own.Shading && Entry.bTwoSided == Own.bTwoSided)
			{
				Ranked.Add(Other);
			}
		}
		TSet<FGuid> OwnImages;
		for (const int32 Texture : Own.Textures)
		{
			OwnImages.Add(Problem.Textures[Texture].Content);
		}
		OwnImages.Remove(FGuid());
		const auto SameImages = [&Problem, &OwnImages](int32 Other) {
			int32 Count = 0;
			for (const int32 Texture : Problem.Materials[Other].Textures)
			{
				Count += OwnImages.Contains(Problem.Textures[Texture].Content) ? 1 : 0;
			}
			return Count;
		};
		const auto SameBase = [&Problem, OwnBase](int32 Other) { return Problem.Materials[Other].Material->GetMaterial() == OwnBase; };
		Ranked.Sort([&](int32 L, int32 R) {
			const int32 ImagesL = SameImages(L), ImagesR = SameImages(R);
			if (ImagesL != ImagesR)
			{
				return ImagesL > ImagesR;
			}
			return SameBase(L) != SameBase(R) ? SameBase(L) : Problem.Materials[L].SeenM2 > Problem.Materials[R].SeenM2;
		});
		for (int32 Rank = 0; Rank < Ranked.Num() && Rank < MaxVariants; ++Rank)
		{
			const int32 Candidate = Group.Candidates.Add(Ranked[Rank]);
			Group.SwapLoss.Add(0.0);
			for (const TWeakObjectPtr<UStaticMeshComponent>& Weak : Group.Components)
			{
				double Area = 0.0;
				TArray<FVector2f> Needs;
				if (const UStaticMeshComponent* Component = Weak.Get(); Component && SlotSurface(Gathering, Sight, *Component, Group.Slot, Area, Needs))
				{
					AddUses(Problem, *Component, Group.Slot, Ranked[Rank], Area, Needs, At, Candidate);
				}
			}
		}
	}
}

void SetCandidate(FProblem& Problem, int32 GroupAt, int32 Candidate)
{
	const FSlotGroup& Group = Problem.Groups[GroupAt];
	for (int32 At = 0; At < Group.Components.Num(); ++At)
	{
		UStaticMeshComponent* Component = Group.Components[At].Get();
		if (!Component)
		{
			continue;
		}
		if (Candidate > 0 && Group.Candidates.IsValidIndex(Candidate))
		{
			Component->SetMaterial(Group.Slot, Problem.Materials[Group.Candidates[Candidate]].Material.Get());
			continue;
		}
		// Back to the overrides as found (the slot may have had none: it then draws the mesh's own material again).
		const TArray<TWeakObjectPtr<UMaterialInterface>>& Found = Group.Overrides[At];
		Component->OverrideMaterials.SetNum(Found.Num());
		for (int32 Slot = 0; Slot < Found.Num(); ++Slot)
		{
			Component->OverrideMaterials[Slot] = Found[Slot].Get();
		}
		Component->MarkRenderStateDirty();
	}
}

int32 CountVariants(const FProblem& Problem)
{
	int32 Count = 0;
	for (const FSlotGroup& Group : Problem.Groups)
	{
		Count += Group.Candidates.Num() - 1;
	}
	return Count;
}
} // namespace McpBudgetAllocate
