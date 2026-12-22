// Copyright (c) 2025 EngineWire Contributors
//
// The change and its surroundings (McpPreflight.h): every package file under the content roots (on disk, and those the
// provider reports gone from disk), their states as the status pass (McpPreflightStart.cpp) left them in the provider's
// cache, the asset registry's references of each, the map of each one-file-per-actor package, and the packages the
// editor holds unsaved; only what the caller may see. A package kept in a file of its own beside a level (World
// Partition, one file per actor) is the level's map's: it lies under a root, and is the caller's, when its map is, and
// each root's __ExternalActors__ and __ExternalObjects__ mirrors are read with the root, also when gone from disk. A
// file gone from disk is in the change while the provider reported it in this call and still holds it. A provider that
// gives a state for none of the files, or could not read them in this call, is refused: nothing was judged. So is a root
// the caller named that is no folder: an asset's path (its own references would be all there is to judge a delete by),
// or a path nothing is at.

#include "Preflight/McpPreflight.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpPreflight
{
namespace
{
bool PfUnder(const FString& Path, const TArray<FString>& Roots)
{
	return Roots.ContainsByPredicate([&Path](const FString& Root) { return Path == Root || Path.StartsWith(Root + TEXT("/")); });
}

FString PfFolderOf(const FString& Path)
{
	return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Path + TEXT("/")));
}

FString PfPackageOf(const FString& File)
{
	FString Package;
	return FPackageName::TryConvertFilenameToLongPackageName(File, Package) ? Package : FString();
}

bool PfIsPackageFile(const FString& File)
{
	return File.EndsWith(FPackageName::GetAssetPackageExtension()) || File.EndsWith(FPackageName::GetMapPackageExtension());
}

// Whether Root is a folder: one on disk, or one gone from it with files under it that Rows, the provider's, still holds.
bool PfIsFolder(const FString& Root, const TArray<McpLocks::FFile>& Rows)
{
	return IFileManager::Get().DirectoryExists(*PfFolderOf(Root))
		|| (!FPackageName::DoesPackageExist(Root) && Rows.ContainsByPredicate([&Root](const McpLocks::FFile& Row) { return UnderRoots(Row.Package, {Root}); }));
}
} // namespace

FString MapOfExternal(const FString& Package, TFunctionRef<bool(const FString&)> Known)
{
	for (const TCHAR* Folder : {TEXT("/__ExternalActors__/"), TEXT("/__ExternalObjects__/")})
	{
		const int32 At = Package.Find(Folder);
		if (At == INDEX_NONE)
		{
			continue;
		}
		// <mount>/__ExternalActors__/<map path>/<hash folders>/<name>: the map is the longest such path that exists
		const FString Mount = Package.Left(At);
		TArray<FString> Parts;
		Package.Mid(At + FCString::Strlen(Folder)).ParseIntoArray(Parts, TEXT("/"));
		for (int32 Keep = Parts.Num() - 1; Keep >= 1; --Keep)
		{
			const FString Map = Mount + TEXT("/") + FString::Join(TArrayView<const FString>(Parts.GetData(), Keep), TEXT("/"));
			if (Known(Map))
			{
				return Map;
			}
		}
	}
	return FString();
}

FString JudgedAs(const FString& Package)
{
	return McpReplyJudge::AnswersTo(Package);
}

bool UnderRoots(const FString& Package, const TArray<FString>& Roots)
{
	return PfUnder(Package, Roots) || PfUnder(JudgedAs(Package), Roots);
}

bool CallerMaySee(const FString& Package)
{
	return McpCapabilityPrincipal::ActiveRequestPermitsPath(JudgedAs(Package));
}

TArray<FString> RootFolders(const TArray<FString>& Roots)
{
	TArray<FString> Dirs;
	for (const FString& Root : Roots)
	{
		Dirs.AddUnique(PfFolderOf(Root));
		// a mount root's folder holds its mirrors already, and a root inside a mirror has none
		int32 Slash = INDEX_NONE;
		if (!Root.Mid(1).FindChar(TEXT('/'), Slash) || JudgedAs(Root) != Root)
		{
			continue;
		}
		for (const TCHAR* Mirror : {TEXT("/__ExternalActors__"), TEXT("/__ExternalObjects__")})
		{
			const FString Path = Root.Left(Slash + 1) + Mirror + Root.Mid(Slash + 1);
			if (!PfUnder(Path, Roots))
			{
				Dirs.AddUnique(PfFolderOf(Path));
			}
		}
	}
	return Dirs;
}

FProviderTraits TraitsOf(const FString& Provider)
{
	FProviderTraits Traits;
	if (Provider == TEXT("Subversion") || Provider == TEXT("Perforce"))
	{
		Traits.bStatusesGoneFolders = true;
	}
	else if (Provider == TEXT("Git"))
	{
		Traits.bStampsStates = false, Traits.FetchConcurrency = EConcurrency::Synchronous;
	}
	return Traits;
}

bool GoneFileCounts(const McpLocks::FState& State, const FDateTime& Stamp, const FDateTime& Asked, bool bStampsStates)
{
	return (!bStampsStates || Stamp >= Asked) && (State.bControlled || State.bAdded);
}

TSet<FString> PackageFilesUnder(const TArray<FString>& Dirs)
{
	TSet<FString> Files;
	for (const FString& Dir : Dirs)
	{
		TArray<FString> Found;
		IFileManager::Get().FindFilesRecursive(Found, *Dir, TEXT("*"), true, false);
		for (const FString& File : Found)
		{
			if (PfIsPackageFile(File))
			{
				Files.Add(FPaths::ConvertRelativePathToFull(File));
			}
		}
	}
	return Files;
}

bool ReadChange(FCall& Call, FString& OutWhy, FString& OutCode)
{
	FRead& Out = Call.Read;
	ISourceControlModule& Module = ISourceControlModule::Get();
	if (!Module.IsEnabled() || !Module.GetProvider().IsAvailable() || Module.GetProvider().GetName().ToString() != Out.Provider)
	{
		OutWhy = FString::Printf(TEXT("%s was turned off, disconnected or replaced while the states were read, so nothing could be judged: run this again."), *Out.Provider);
		OutCode = TEXT("SOURCE_CONTROL_UNAVAILABLE");
		return false;
	}
	if (!Call.Unanswered.IsEmpty())
	{
		OutWhy = FString::Printf(TEXT("%s could not read the files' states (%s), and what it knew of them before may be out of date, so nothing could be judged: put that right and run this again."),
			*Out.Provider, *Call.Unanswered);
		OutCode = TEXT("SOURCE_CONTROL_UNAVAILABLE");
		return false;
	}
	ISourceControlProvider& Provider = Module.GetProvider();
	// only the files the caller may see: whether a package outside its paths exists is not this caller's to learn
	TArray<McpLocks::FFile> Rows;
	for (const FString& File : Call.Files)
	{
		McpLocks::FFile Row;
		Row.File = File, Row.Package = PfPackageOf(File);
		if (!Row.Package.IsEmpty() && PfIsPackageFile(File) && CallerMaySee(Row.Package))
		{
			Rows.Add(Row);
		}
	}
	// the status pass has just updated these files: their states are read from the provider's cache, not asked again
	McpLocks::ReadCachedStates(Rows);
	// a provider that answered for none of the files judged nothing: no state is not "not controlled"
	if (Rows.Num() > 0 && !Rows.ContainsByPredicate([](const McpLocks::FFile& Row) { return Row.State.bKnown; }))
	{
		OutWhy = FString::Printf(TEXT("%s reported no state for any of the %d package files under %s, so nothing could be judged: check its connection and run this again."),
			*Out.Provider, Rows.Num(), *FString::Join(Out.Roots, TEXT(", ")));
		OutCode = TEXT("SOURCE_CONTROL_UNAVAILABLE");
		return false;
	}
	// a file gone from disk that the provider no longer reported, or no longer holds, is a stale cache entry
	const bool bStamps = TraitsOf(Out.Provider).bStampsStates;
	Rows.RemoveAll([&Provider, &Call, bStamps](const McpLocks::FFile& Row) {
		const FSourceControlStatePtr State = Provider.GetState(Row.File, EStateCacheUsage::Use);
		return !Row.State.bOnDisk && (!State.IsValid() || !GoneFileCounts(Row.State, State->GetTimeStamp(), Call.Asked, bStamps));
	});
	const FString* NoFolder = Call.bRootsSent ? Out.Roots.FindByPredicate([&Rows](const FString& Root) { return !PfIsFolder(Root, Rows); }) : nullptr;
	if (NoFolder)
	{
		OutWhy = FString::Printf(TEXT("%s is no content folder here, and %s reports no package file under it: paths are the folders judged. To judge one asset, name it in packages, with the folder that holds it and what may refer to it in paths."),
			**NoFolder, *Out.Provider);
		OutCode = TEXT("INVALID_ARGUMENT");
		return false;
	}
	// unsaved: packages the editor holds changed
	TSet<FString> Dirty;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (It->IsDirty() && UnderRoots(It->GetName(), Out.Roots))
		{
			Dirty.Add(It->GetName());
		}
	}
	TSet<FString> NamedSet;
	for (const FString& Each : Call.Named)
	{
		NamedSet.Add(FPackageName::ObjectPathToPackageName(Each.TrimStartAndEnd()));
	}
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	TSet<FString> KnownNames;
	for (McpLocks::FFile& Row : Rows)
	{
		Row.Class = McpLocks::Classify(Row.State, Row.Detail);
		const McpLocks::FState& S = Row.State;
		FPackage P;
		P.Package = Row.Package, P.File = Row;
		P.bLocal = S.bOnDisk;
		P.bOnServer = S.bControlled && !S.bAdded;
		P.bModified = S.bModified || S.bAdded;
		P.bDiffers = P.bOnServer && (S.bModified || !S.bCurrent || S.bDeleted);
		P.bUnsaved = Dirty.Contains(Row.Package);
		// pending: marked for add or delete, checked out, changed here, or changed in the editor and not saved yet
		const bool bPending = S.bAdded || S.bDeleted || (S.bControlled && (S.bCheckedOut || S.bModified || P.bUnsaved)) || (!S.bControlled && S.bOnDisk && NamedSet.Contains(Row.Package));
		const FString Op = S.bDeleted || (!S.bOnDisk && P.bOnServer) ? TEXT("delete") : S.bAdded || !S.bControlled ? TEXT("add") : TEXT("edit");
		if (NamedSet.IsEmpty() ? bPending && (S.bControlled || S.bAdded) : NamedSet.Contains(Row.Package))
		{
			if (bPending)
			{
				P.Op = Op;
			}
			else
			{
				Out.Unchanged.Add(Row.Package);
			}
		}
		if (P.bLocal)
		{
			TArray<FName> Deps;
			Registry.GetDependencies(FName(*Row.Package), Deps, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::NoRequirements);
			for (const FName Dep : Deps)
			{
				const FString Name = Dep.ToString();
				if (Name != Row.Package && !FPackageName::IsScriptPackage(Name) && CallerMaySee(Name))
				{
					P.Deps.Add(Name);
				}
			}
		}
		KnownNames.Add(Row.Package);
		Out.Packages.Add(MoveTemp(P));
	}
	for (FPackage& P : Out.Packages)
	{
		P.Map = MapOfExternal(P.Package, [&](const FString& Map) { return KnownNames.Contains(Map) || FPackageName::DoesPackageExist(Map); });
	}
	// a named package (under the roots: the handler refused one outside them) with no file here or on the server
	for (const FString& Each : NamedSet)
	{
		if (!KnownNames.Contains(Each))
		{
			OutWhy = FString::Printf(TEXT("%s has no file under %s here and none the provider knows there."), *Each, *FString::Join(Out.Roots, TEXT(", "))), OutCode = TEXT("ASSET_NOT_FOUND");
			return false;
		}
	}
	return true;
}
} // namespace McpPreflight
