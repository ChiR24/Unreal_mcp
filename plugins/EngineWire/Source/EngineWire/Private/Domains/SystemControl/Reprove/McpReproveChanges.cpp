// Copyright (c) 2025 EngineWire Contributors
//
// Which changes since an audit's last run touch what it reads (McpReprove.h). A package reaches an audit through the
// asset registry's referencers, so an edited texture touches the folder audit of the materials using it and the level
// audits whose actors draw with them. Where it cannot tell (a deleted package's class, users past the referencers it
// follows), it says touched.

#include "Domains/SystemControl/Reprove/McpReprove.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpReprove
{
namespace
{
UWorld* EditorWorld()
{
	return McpHandlerUtils::GetEditorWorld();
}

bool Under(const FString& Package, const FString& Folder)
{
	FString Root = Folder;
	Root.RemoveFromEnd(TEXT("/"));
	return Package == Root || Package.StartsWith(Root + TEXT("/"));
}

// The asset paths a param holds: a string or an array of strings, as package names.
void ParamPaths(const TSharedPtr<FJsonObject>& Params, const FString& Name, TArray<FString>& Out)
{
	const TSharedPtr<FJsonValue> Value = Params.IsValid() ? Params->TryGetField(Name) : nullptr;
	if (!Value.IsValid())
	{
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Items;
	if (Value->Type == EJson::Array)
	{
		Items = Value->AsArray();
	}
	else
	{
		Items.Add(Value);
	}
	for (const TSharedPtr<FJsonValue>& Item : Items)
	{
		FString Text;
		if (Item.IsValid() && Item->TryGetString(Text) && Text.StartsWith(TEXT("/")))
		{
			Out.Add(Text.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Text) : Text);
		}
	}
}

// True when one of Package's assets is of a class in Classes (or a child of one); a package the registry no longer
// knows (deleted) may have been, so it counts.
bool OfClass(FName Package, const TArray<FString>& Classes)
{
	if (Classes.Contains(TEXT("Object")))
	{
		return true;
	}
	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssetsByPackageName(Package, Assets, true);
	if (Assets.IsEmpty())
	{
		return true;
	}
	for (const FAssetData& Asset : Assets)
	{
		if (Classes.Contains(MCP_ASSET_DATA_CLASS_NAME(Asset)))
		{
			return true;
		}
		for (const UClass* Class = MCP_ASSET_DATA_FIND_CLASS(Asset); Class; Class = Class->GetSuperClass())
		{
			if (Classes.Contains(Class->GetName()))
			{
				return true;
			}
		}
	}
	return false;
}

bool ActorOfClass(const FChange& Change, const TArray<FString>& Classes)
{
	if (Classes.IsEmpty() || Change.Class.IsEmpty())
	{
		return true;
	}
	for (const UClass* Class = FindObject<UClass>(nullptr, *Change.Class); Class; Class = Class->GetSuperClass())
	{
		if (Classes.Contains(Class->GetName()))
		{
			return true;
		}
	}
	return false;
}

// The open level's package, and the folder its one-file-per-actor packages live in.
bool InLevel(FName Package, FString& OutLevel)
{
	const UWorld* World = EditorWorld();
	if (!World)
	{
		return false;
	}
	OutLevel = World->GetOutermost()->GetName();
	const FString Name = Package.ToString();
	return Name == OutLevel || Under(Name, ULevel::GetExternalActorsPath(OutLevel));
}
} // namespace

void ChangesSince(uint64 Seq, FChangeSet& Out, const TArray<FString>& Prefixes)
{
	using namespace McpChangeJournal;
	const FJournalState& State = JournalState();
	Out.ToSeq = State.Seq;
	Out.Prefixes = Prefixes;
	// A held caller's own rows dropped, not every caller's: that other teams changed thousands of objects is theirs.
	Out.bLost = DroppedFor(Prefixes) > Seq;
	for (const FJournalEntry& Entry : State.Entries)
	{
		// A save or an open with no edit leaves what an audit reads as it was; an opened level is new actors.
		const bool bOnlySaved = (Entry.Events & ~(JournalSaved | JournalOpened)) == 0 && !(Entry.bLevel && (Entry.Events & JournalOpened));
		if (Entry.LastSeq <= Seq || bOnlySaved)
		{
			continue;
		}
		FChange& Change = Out.Changes.AddDefaulted_GetRef();
		Change.bActor = Entry.bActor;
		Change.Path = Entry.Path;
		Change.bWithin = Prefixes.IsEmpty() || WithinPrefixes(Entry, Prefixes);
		if (const AActor* Actor = Entry.Actor.Get())
		{
			Change.Class = Actor->GetClass()->GetPathName();
		}
	}
}

const FReached& FReach::Of(FName Package)
{
	if (const FReached* Found = Known.Find(Package))
	{
		return *Found;
	}
	FReached Out;
	Out.Packages.Add(Package);
	TSet<FName> Seen = {Package};
	for (int32 At = 0; At < Out.Packages.Num(); ++At)
	{
		// A package whose referencers are not asked for may be used by what an audit reads: the reach is cut, not whole.
		if (Out.Packages.Num() >= Limit)
		{
			Out.bOverflow = true;
			break;
		}
		TArray<FName> Referencers;
		IAssetRegistry::GetChecked().GetReferencers(Out.Packages[At], Referencers, UE::AssetRegistry::EDependencyCategory::Package);
		for (FName Each : Referencers)
		{
			if (!Seen.Contains(Each))
			{
				Seen.Add(Each);
				Out.Packages.Add(Each);
			}
		}
	}
	return Known.Add(Package, MoveTemp(Out));
}

FString Touched(const FFootprint& Footprint, const TSharedPtr<FJsonObject>& Params, const FChangeSet& Changes, FReach& Reach)
{
	if (Footprint.bLive)
	{
		return FString::Printf(TEXT("always run again: %s"), *Footprint.LiveWhy);
	}
	if (Changes.bLost)
	{
		return TEXT("the change journal dropped changes made since its last run, so what changed is not known");
	}
	TArray<FString> Folders, Subjects;
	for (const FString& Param : Footprint.PathParams)
	{
		ParamPaths(Params, Param, Folders);
	}
	// A held caller's audit of no folder reads its own prefixes, as the audit itself does.
	const bool bHeld = !Changes.Prefixes.IsEmpty();
	if (Folders.IsEmpty() && bHeld)
	{
		Folders.Append(Changes.Prefixes);
	}
	else if (Folders.IsEmpty())
	{
		Folders.Add(TEXT("/Game"));
	}
	for (const FString& Param : Footprint.SubjectParams)
	{
		ParamPaths(Params, Param, Subjects);
	}
	FString Level;
	for (const FChange& Change : Changes.Changes)
	{
		if (Change.bActor)
		{
			if (Footprint.bActors && Change.bWithin && ActorOfClass(Change, Footprint.ActorClasses))
			{
				return FString::Printf(TEXT("the actor %s changed"), *Change.Path);
			}
			continue;
		}
		const FName Package(*Change.Path);
		if (Footprint.bActors && Change.bWithin && InLevel(Package, Level))
		{
			return FString::Printf(TEXT("the level %s changed"), *Change.Path);
		}
		if (Footprint.AssetClasses.IsEmpty() && Subjects.IsEmpty() && !Footprint.bLevelAssets)
		{
			continue;
		}
		const FReached& Users = Reach.Of(Package);
		for (FName User : Users.Packages)
		{
			const FString Name = User.ToString();
			// What uses it reaches a held caller's audit only when it is the caller's own.
			if (bHeld && !McpCapabilityPrincipal::PathWithinAny(Changes.Prefixes, Name))
			{
				continue;
			}
			const FString Via = User == Package ? FString() : FString::Printf(TEXT(", which %s uses"), *Name);
			if (Footprint.bLevelAssets && InLevel(User, Level))
			{
				return FString::Printf(TEXT("%s changed%s, and the level's actors draw with it"), *Change.Path, *Via);
			}
			if (Subjects.ContainsByPredicate([&](const FString& Subject) { return Subject == Name; }))
			{
				return FString::Printf(TEXT("%s changed%s"), *Change.Path, *(User == Package ? FString(TEXT(", the asset it judges")) : Via));
			}
			if (!Footprint.AssetClasses.IsEmpty() && Folders.ContainsByPredicate([&](const FString& Folder) { return Under(Name, Folder); }) &&
				OfClass(User, Footprint.AssetClasses))
			{
				return FString::Printf(TEXT("%s changed%s, under the folder it audits"), *Change.Path, *Via);
			}
		}
		if (Users.bOverflow && Change.bWithin)
		{
			return FString::Printf(TEXT("%s changed, and the packages using it are more than the %d followed: one not followed may be what it reads"),
				*Change.Path, Reach.GetLimit());
		}
	}
	return FString();
}
} // namespace McpReprove
