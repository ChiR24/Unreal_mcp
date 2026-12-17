#include "Foundation/McpLiveStateRevisionTracker.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpLiveStateRevisions.h"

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

// The map a package counts as, as the path gate counts an actor by its level's map: a file of one actor or object
// (<mount>/__ExternalActors__/<map path>/<x>/<yy>/<hash>) is its map's, and a Play copy (UEDPIE_<n>_) its source's.
FString CountedPackage(const FString& PackageName)
{
	for (const TCHAR* Folder : { TEXT("/__ExternalActors__/"), TEXT("/__ExternalObjects__/") })
	{
		const int32 At = PackageName.Find(Folder, ESearchCase::CaseSensitive);
		if (At != INDEX_NONE)
		{
			FString Map = PackageName.Left(At) + TEXT("/") + PackageName.Mid(At + FCString::Strlen(Folder));
			for (int32 Level = 0; Level < 3; ++Level)
			{
				int32 Slash = INDEX_NONE;
				if (Map.FindLastChar(TEXT('/'), Slash) && Slash > 0)
				{
					Map.LeftInline(Slash);
				}
			}
			return Map;
		}
	}
	return UWorld::RemovePIEPrefix(PackageName);
}

// A change to one package moves the whole editor's revision and that of each reach the package lies inside.
void AdvanceFor(EMcpStateKind Kind, const FString& PackageName)
{
	const FString Counted = CountedPackage(PackageName);
	FMcpLiveStateRevisions::Get().AdvanceWithin(Kind, [&Counted](const TArray<FString>& Prefixes)
	{
		return McpCapabilityPrincipal::PathWithinAny(Prefixes, Counted);
	});
}

// A reach's share of the editor's selection: what of the selected actors, components and objects lies inside its
// prefixes, by name (an actor by its level's map). The selection is the editor's, one for every caller.
uint32 SelectionPrint(const TArray<FString>& Prefixes)
{
	TArray<FString> Names;
	if (GEditor)
	{
		for (USelection* Set : { GEditor->GetSelectedActors(), GEditor->GetSelectedComponents(), GEditor->GetSelectedObjects() })
		{
			if (!Set)
			{
				continue;
			}
			for (FSelectionIterator It(*Set); It; ++It)
			{
				const UObject* Object = *It;
				if (Object && McpCapabilityPrincipal::PathWithinAny(Prefixes, McpCapabilityPrincipal::PackageCountedFor(Object)))
				{
					Names.Add(Object->GetPathName());
				}
			}
		}
	}
	Names.Sort();
	uint32 Print = GetTypeHash(Names.Num());
	for (const FString& Name : Names)
	{
		Print = HashCombine(Print, GetTypeHash(Name));
	}
	return Print;
}

// The editor world's current level's map, which new actors go to: a caller's level revision moves when it becomes
// or stops being one of its levels.
FString CurrentLevelPackage()
{
	const UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
	const ULevel* Current = World ? World->GetCurrentLevel() : nullptr;
	return Current ? CountedPackage(Current->GetOutermost()->GetName()) : FString();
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
	FMcpLiveStateRevisions::Get().SetSelectionPrinter(&SelectionPrint);
	LastCurrentLevel() = CurrentLevelPackage();
	State.Selection = USelection::SelectionChangedEvent.AddLambda(
		[](UObject*) { FMcpLiveStateRevisions::Get().AdvanceSelection(&SelectionPrint); });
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

	FMcpLiveStateRevisions::Get().SetSelectionPrinter(nullptr);
	State = FMcpLiveStateDelegateHandles();
}
