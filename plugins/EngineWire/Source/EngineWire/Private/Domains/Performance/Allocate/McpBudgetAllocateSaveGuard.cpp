// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets' measure kept out of saves (McpBudgetAllocateCall.h): the packages its temporary state lives in, and
// the save hooks that put the assets back around a save of one of them.

#include "Domains/Performance/Allocate/McpBudgetAllocateCall.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

namespace McpBudgetAllocate
{
void GuardSaves(FSaveGuard& Guard, const FProblem& Problem, const FHeldComponents& Components, TFunction<void(bool)> Hold)
{
	for (const FTexture& Texture : Problem.Textures)
	{
		if (const UTexture2D* Each = Texture.Texture.Get())
		{
			Guard.Touched.Add(Each->GetOutermost());
		}
	}
	for (const TPair<int32, TArray<FHeldComponent>>& Mesh : Components)
	{
		for (const FHeldComponent& Held : Mesh.Value)
		{
			if (const UStaticMeshComponent* Component = Held.Component.Get())
			{
				Guard.Touched.Add(Component->GetOutermost());
			}
		}
	}
	for (const FSlotGroup& Group : Problem.Groups)
	{
		for (const TWeakObjectPtr<UStaticMeshComponent>& Component : Group.Components)
		{
			if (Component.IsValid())
			{
				Guard.Touched.Add(Component->GetOutermost());
			}
		}
	}
	TSet<TWeakObjectPtr<UPackage>> Touched = Guard.Touched;
	Guard.PreSave = UPackage::PreSavePackageWithContextEvent.AddLambda([Touched, Hold](UPackage* Package, FObjectPreSaveContext) {
		if (Touched.Contains(Package))
		{
			Hold(false);
		}
	});
	Guard.Saved = UPackage::PackageSavedWithContextEvent.AddLambda([Touched, Hold](const FString&, UPackage* Package, FObjectPostSaveContext) {
		if (Touched.Contains(Package))
		{
			Hold(true);
		}
	});
}

void ReleaseSaves(FSaveGuard& Guard)
{
	UPackage::PreSavePackageWithContextEvent.Remove(Guard.PreSave);
	UPackage::PackageSavedWithContextEvent.Remove(Guard.Saved);
	Guard.PreSave.Reset();
	Guard.Saved.Reset();
}
} // namespace McpBudgetAllocate
