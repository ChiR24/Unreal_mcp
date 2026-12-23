#include "Foundation/McpLiveStateRevisionTracker.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpLiveStateRevisions.h"
#include "Core/Security/McpReplyJudge.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Modules/ModuleManager.h"
#include "Selection.h"
#include "UObject/Package.h"

namespace
{
struct FMcpLiveStateDelegateHandles
{
	bool bStarted = false;
	FDelegateHandle Selection;
	FDelegateHandle MapChange;
	FDelegateHandle NewCurrentLevel;
	FDelegateHandle AssetAdded;
	FDelegateHandle AssetRemoved;
	FDelegateHandle PackageDirty;
};

FMcpLiveStateDelegateHandles& Handles()
{
	static FMcpLiveStateDelegateHandles State;
	return State;
}

void Advance(EMcpStateKind Kind)
{
	FMcpLiveStateRevisions::Get().Advance(Kind);
}

// A change to one package moves the whole editor's revision and that of each reach the package lies inside, a file of one
// actor or object and a Play copy counted as their map.
void AdvanceFor(EMcpStateKind Kind, const FString& PackageName)
{
	const FString Counted = McpReplyJudge::AnswersTo(PackageName);
	FMcpLiveStateRevisions::Get().AdvanceWithin(Kind, [&Counted](const TArray<FString>& Prefixes)
	{
		return McpCapabilityPrincipal::PathWithinAny(Prefixes, Counted);
	});
}

// The editor's selected actors, components and objects by the package each counts as (an actor its level's map), with a
// print of their names per package: the names up each one's outers, summed, so the order they were selected in is no change.
FMcpSelectedPackages SelectedPackages()
{
	FMcpSelectedPackages Out;
	if (!GEditor)
	{
		return Out;
	}
	for (USelection* Set : { GEditor->GetSelectedActors(), GEditor->GetSelectedComponents(), GEditor->GetSelectedObjects() })
	{
		if (!Set)
		{
			continue;
		}
		for (FSelectionIterator It(*Set); It; ++It)
		{
			const UObject* Selected = *It;
			if (!Selected)
			{
				continue;
			}
			uint32 Print = 0;
			for (const UObject* Each = Selected; Each; Each = Each->GetOuter())
			{
				Print = HashCombine(Print, GetTypeHash(Each->GetFName()));
			}
			Out.FindOrAdd(McpCapabilityPrincipal::PackageCountedFor(Selected)) += Print;
		}
	}
	return Out;
}

// The editor world's current level's map, which new actors go to: a caller's level revision moves when it becomes
// or stops being one of its levels.
FString CurrentLevelPackage()
{
	const UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
	const ULevel* Current = World ? World->GetCurrentLevel() : nullptr;
	return Current ? McpReplyJudge::AnswersTo(Current->GetOutermost()->GetName()) : FString();
}

FString& LastCurrentLevel()
{
	static FString Last;
	return Last;
}
}

void McpStartLiveStateTracking()
{
	FMcpLiveStateDelegateHandles& State = Handles();
	if (State.bStarted)
	{
		return;
	}
	State.bStarted = true;

	// A caller held to content paths is counted only what lies inside them (FMcpLiveStateRevisions::AdvanceWithin): its
	// share of the selection, its packages and assets, its levels becoming or leaving current. A new map replaces the
	// world every caller works in, so it moves every caller's level revision.
	// The tracker may start before the editor has a world (then none is current until the first map change).
	FMcpLiveStateRevisions::Get().SetSelection(SelectedPackages());
	LastCurrentLevel() = CurrentLevelPackage();
	State.Selection = USelection::SelectionChangedEvent.AddLambda(
		[](UObject*) { FMcpLiveStateRevisions::Get().AdvanceSelection(SelectedPackages()); });
	State.MapChange = FEditorDelegates::MapChange.AddLambda([](uint32 Flags)
	{
		LastCurrentLevel() = CurrentLevelPackage();
		if (Flags & (MapChangeEventFlags::NewMap | MapChangeEventFlags::WorldTornDown))
		{
			Advance(EMcpStateKind::Level);
			return;
		}
		FMcpLiveStateRevisions::Get().AdvanceWithin(EMcpStateKind::Level, [](const TArray<FString>&) { return false; });
	});
	State.NewCurrentLevel = FEditorDelegates::NewCurrentLevel.AddLambda([]()
	{
		const FString Was = LastCurrentLevel();
		const FString Now = CurrentLevelPackage();
		LastCurrentLevel() = Now;
		FMcpLiveStateRevisions::Get().AdvanceWithin(EMcpStateKind::Level, [&Was, &Now](const TArray<FString>& Prefixes)
		{
			return McpCapabilityPrincipal::PathWithinAny(Prefixes, Was) || McpCapabilityPrincipal::PathWithinAny(Prefixes, Now);
		});
	});
	State.PackageDirty = UPackage::PackageMarkedDirtyEvent.AddLambda(
		[](UPackage* Package, bool) { AdvanceFor(EMcpStateKind::Package, Package ? Package->GetName() : FString()); });

	IAssetRegistry& Registry =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	State.AssetAdded = Registry.OnAssetAdded().AddLambda(
		[](const FAssetData& Asset) { AdvanceFor(EMcpStateKind::AssetRegistry, Asset.PackageName.ToString()); });
	State.AssetRemoved = Registry.OnAssetRemoved().AddLambda(
		[](const FAssetData& Asset) { AdvanceFor(EMcpStateKind::AssetRegistry, Asset.PackageName.ToString()); });
}

void McpStopLiveStateTracking()
{
	FMcpLiveStateDelegateHandles& State = Handles();
	if (!State.bStarted)
	{
		return;
	}
	State.bStarted = false;

	USelection::SelectionChangedEvent.Remove(State.Selection);
	FEditorDelegates::MapChange.Remove(State.MapChange);
	FEditorDelegates::NewCurrentLevel.Remove(State.NewCurrentLevel);
	UPackage::PackageMarkedDirtyEvent.Remove(State.PackageDirty);

	// Only touch the asset registry if its module is still loaded: during editor
	// shutdown it can already be gone, and LoadModuleChecked would resurrect or
	// assert instead of quietly unbinding.
	if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
	{
		IAssetRegistry& Registry =
			FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		Registry.OnAssetAdded().Remove(State.AssetAdded);
		Registry.OnAssetRemoved().Remove(State.AssetRemoved);
	}

	State = FMcpLiveStateDelegateHandles();
}
