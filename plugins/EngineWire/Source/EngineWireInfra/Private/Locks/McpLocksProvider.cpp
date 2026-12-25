// Copyright (c) 2025 EngineWire Contributors
//
// The closure of an edit (from the asset registry and the editor level) and the files' states from the editor's
// source control provider, read in one batched status update (or, for a caller that has just updated them, from the
// provider's cache).

#include "Locks/McpLocks.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
#include "UObject/UObjectHash.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpLocks
{
namespace
{
void LkAdd(TArray<FFile>& Out, TSet<FString>& Seen, const FString& Package, const FString& Why, TArray<FString>& OutRefused)
{
	if (Seen.Contains(Package))
	{
		return;
	}
	Seen.Add(Package);
	if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
	{
		OutRefused.Add(Package);
		return;
	}
	FFile File;
	File.Package = Package;
	File.File = FPaths::ConvertRelativePathToFull(SourceControlHelpers::PackageFilename(Package));
	File.Why = Why;
	File.State.bOnDisk = FPaths::FileExists(File.File);
	Out.Add(File);
}

// A package's referencers, each saved again when it is renamed or deleted; through a redirector, its referencers too.
void LkReferencers(IAssetRegistry& Registry, const FString& Package, TArray<FFile>& Out, TSet<FString>& Seen, TArray<FString>& OutRefused)
{
	TArray<FString> Queue{Package};
	for (int32 Index = 0; Index < Queue.Num(); ++Index)
	{
		TArray<FName> Referencers;
		Registry.GetReferencers(FName(*Queue[Index]), Referencers);
		for (const FName Each : Referencers)
		{
			const FString Name = Each.ToString();
			if (Seen.Contains(Name) || FPackageName::IsScriptPackage(Name) || Name.StartsWith(TEXT("/Engine/")))
			{
				continue;
			}
			TArray<FAssetData> Assets;
			Registry.GetAssetsByPackageName(Each, Assets);
			const bool bRedirector = Assets.Num() > 0 && Assets[0].IsRedirector();
			LkAdd(Out, Seen, Name, bRedirector ? FString::Printf(TEXT("redirector to %s, saved again"), *Queue[Index]) : FString::Printf(TEXT("references %s, saved again"), *Queue[Index]), OutRefused);
			if (bRedirector)
			{
				Queue.Add(Name);
			}
		}
	}
}

AActor* LkActor(UWorld* World, const FString& Name)
{
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			continue;
		}
		if (It->GetActorLabel() == Name || It->GetName() == Name)
		{
			return *It;
		}
	}
	return nullptr;
}

// The file an actor is saved in: its own with one file per actor (World Partition), else the map holding it.
FString LkActorFile(const AActor* Actor)
{
	return Actor->IsPackageExternal() && Actor->GetExternalPackage() ? Actor->GetExternalPackage()->GetName() : Actor->GetLevel()->GetOutermost()->GetName();
}

// Deleting an actor clears every pointer to it (the editor's delete does, so it can be garbage collected): each actor
// that points at it or at one of its components (an attached child, a target, a level script) is saved again.
void LkActorReferencers(UWorld* World, AActor* Target, TArray<FFile>& Out, TSet<FString>& Seen, TArray<FString>& OutRefused)
{
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Other = *It;
		if (Other == Target)
		{
			continue;
		}
		TArray<UObject*> Holders{Other};
		ForEachObjectWithOuter(Other, [&Holders](UObject* Inner) { Holders.Add(Inner); }, MCP_GET_OBJECTS_NESTED);
		TArray<UObject*> Refs;
		FReferenceFinder Finder(Refs, nullptr, false, true, false, true);
		for (UObject* Holder : Holders)
		{
			Finder.FindReferences(Holder);
		}
		if (Refs.ContainsByPredicate([Target](const UObject* Ref) { return Ref && (Ref == Target || Ref->IsIn(Target)); }))
		{
			LkAdd(Out, Seen, LkActorFile(Other), FString::Printf(TEXT("actor %s points at %s, saved again when the pointer is cleared"), *Other->GetActorLabel(), *Target->GetActorLabel()), OutRefused);
		}
	}
}
} // namespace

TArray<FFile> Closure(const TArray<FString>& Packages, const TArray<FString>& Actors, const FString& Operation, TArray<FString>& OutUnknown, TArray<FString>& OutRefused)
{
	TArray<FFile> Out;
	TSet<FString> Seen;
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	for (const FString& Path : Packages)
	{
		// A long package name (/Game/..., a mounted plugin's root), as the asset registry names it; an object path is cut to its package.
		const FString Package = FPackageName::ObjectPathToPackageName(Path.TrimStartAndEnd());
		// The caller's paths first: whether a package outside them exists is not this caller's to learn.
		if (FPackageName::IsValidLongPackageName(Package) && !McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
		{
			OutRefused.Add(Package);
			continue;
		}
		if (!FPackageName::IsValidLongPackageName(Package) || !FPackageName::DoesPackageExist(Package))
		{
			OutUnknown.Add(Path);
			continue;
		}
		LkAdd(Out, Seen, Package, Operation == TEXT("edit") ? TEXT("asset edited") : Operation == TEXT("rename") ? TEXT("asset renamed (a redirector stays here)") : TEXT("asset deleted"), OutRefused);
		if (Operation != TEXT("edit"))
		{
			LkReferencers(Registry, Package, Out, Seen, OutRefused);
		}
	}
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	for (const FString& Name : Actors)
	{
		AActor* Actor = World ? LkActor(World, Name) : nullptr;
		if (!Actor)
		{
			OutUnknown.Add(Name);
			continue;
		}
		// A level saving one file per actor (World Partition) keeps each actor in its own package: only that file is
		// touched. Otherwise the actor lives in the map, and editing it saves the whole map.
		const bool bOwnFile = Actor->IsPackageExternal() && Actor->GetExternalPackage();
		const FString Why = bOwnFile ? (Operation == TEXT("delete") ? FString::Printf(TEXT("actor %s's own file (one file per actor), deleted"), *Name)
			: FString::Printf(TEXT("actor %s's own file (one file per actor)"), *Name))
			: FString::Printf(TEXT("the map holding actor %s (not saved one file per actor)"), *Name);
		LkAdd(Out, Seen, LkActorFile(Actor), Why, OutRefused);
		if (Operation == TEXT("delete"))
		{
			LkActorReferencers(World, Actor, Out, Seen, OutRefused);
		}
	}
	return Out;
}

bool ReadStates(TArray<FFile>& Files, FString& OutProvider)
{
	ISourceControlModule& Module = ISourceControlModule::Get();
	if (!Module.IsEnabled() || !Module.GetProvider().IsAvailable())
	{
		return false;
	}
	ISourceControlProvider& Provider = Module.GetProvider();
	OutProvider = Provider.GetName().ToString();
	TArray<FString> Paths;
	for (const FFile& Each : Files)
	{
		Paths.Add(Each.File);
	}
	if (!Paths.IsEmpty())
	{
		TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> Update = ISourceControlOperation::Create<FUpdateStatus>();
		Update->SetUpdateModifiedState(true);
		if (Provider.Execute(Update, Paths, EConcurrency::Synchronous) != ECommandResult::Succeeded) return false;
	}
	ReadCachedStates(Files);
	return true;
}

void ReadCachedStates(TArray<FFile>& Files)
{
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	const bool bCheckOutHolds = CheckOutHolds(Provider.GetName().ToString());
	for (FFile& Each : Files)
	{
		const bool bOnDisk = FPaths::FileExists(Each.File);
		Each.State = FState();
		Each.State.bOnDisk = bOnDisk;
		const FSourceControlStatePtr State = Provider.GetState(Each.File, EStateCacheUsage::Use);
		if (!State.IsValid() || State->IsUnknown())
		{
			continue;
		}
		FState& Out = Each.State;
		Out.bKnown = true;
		Out.bControlled = State->IsSourceControlled();
		Out.bCheckedOut = bCheckOutHolds && State->IsCheckedOut();
		Out.bCheckedOutOther = State->IsCheckedOutOther(&Out.Who);
		Out.bCurrent = State->IsCurrent();
		Out.bAdded = State->IsAdded();
		Out.bDeleted = State->IsDeleted();
		Out.bModified = State->IsModified();
		Out.bConflicted = State->IsConflicted();
		Out.bCanCheckout = State->CanCheckout();
		Out.bOtherBranch = State->IsCheckedOutOrModifiedInOtherBranch();
		if (Out.bOtherBranch)
		{
			Out.Branches = State->GetOtherUserBranchCheckedOuts();
			FString Branch, Action;
			int32 Change = 0;
			if (State->GetOtherBranchHeadModification(Branch, Action, Change))
			{
				Out.Branches += FString::Printf(TEXT("%s%s in %s at change %d"), Out.Branches.IsEmpty() ? TEXT("") : TEXT("; "), *Action, *Branch, Change);
			}
		}
	}
}

bool RunOnFiles(const TArray<FFile>& Files, const TArray<int32>& Which, bool bCheckOut)
{
	TArray<FString> Paths;
	for (const int32 Index : Which)
	{
		Paths.Add(Files[Index].File);
	}
	if (Paths.IsEmpty())
	{
		return true;
	}
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	return bCheckOut ? Provider.Execute(ISourceControlOperation::Create<FCheckOut>(), Paths) == ECommandResult::Succeeded
					 : Provider.Execute(ISourceControlOperation::Create<FRevert>(), Paths) == ECommandResult::Succeeded;
}
} // namespace McpLocks
