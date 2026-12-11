// Copyright (c) 2025 EngineWire Contributors
//
// The change and its surroundings (McpPreflight.h): every package file under the content roots (on disk, and those the
// provider knows that are gone from disk), their states (a status update of the roots, then one of the files), the
// asset registry's references of each, the map of each one-file-per-actor package, and the packages the editor holds
// unsaved. A provider that gives a state for none of the files is refused: nothing was judged.

#include "Preflight/McpPreflight.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SourceControlOperations.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpPreflight
{
namespace
{
bool PfUnder(const FString& Package, const TArray<FString>& Roots)
{
	return Roots.ContainsByPredicate([&Package](const FString& Root) { return Package == Root || Package.StartsWith(Root + TEXT("/")); });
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

bool ReadChange(const TArray<FString>& Roots, const TArray<FString>& Named, FRead& Out, FString& OutWhy, FString& OutCode)
{
	ISourceControlModule& Module = ISourceControlModule::Get();
	if (!Module.IsEnabled() || !Module.GetProvider().IsAvailable())
	{
		OutWhy = TEXT("Source control is off or not connected: turn it on with manage_asset source_control (sourceControlOp enable) and a provider (Perforce, Subversion, Git).");
		OutCode = TEXT("SOURCE_CONTROL_DISABLED");
		return false;
	}
	ISourceControlProvider& Provider = Module.GetProvider();
	Out.Roots = Roots;
	// the files: every package file on disk under the roots, and every one the provider reports there (a delete is
	// gone from disk, still known to the provider)
	TArray<FString> Dirs;
	for (const FString& Root : Roots)
	{
		Dirs.Add(FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Root + TEXT("/"))));
	}
	const FDateTime Asked = FDateTime::Now();
	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> Update = ISourceControlOperation::Create<FUpdateStatus>();
	Update->SetUpdateModifiedState(true);
	Provider.Execute(Update, Dirs, EConcurrency::Synchronous);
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
	for (const FSourceControlStateRef& State : Provider.GetCachedStateByPredicate([&Dirs](const FSourceControlStateRef& S) {
			 return Dirs.ContainsByPredicate([&S](const FString& Dir) { return S->GetFilename().StartsWith(Dir); });
		 }))
	{
		if (PfIsPackageFile(State->GetFilename()))
		{
			Files.Add(FPaths::ConvertRelativePathToFull(State->GetFilename()));
		}
	}
	TArray<McpLocks::FFile> Rows;
	for (const FString& File : Files)
	{
		McpLocks::FFile Row;
		Row.File = File, Row.Package = PfPackageOf(File);
		if (!Row.Package.IsEmpty() && PfIsPackageFile(File))
		{
			Rows.Add(Row);
		}
	}
	// a provider that answered for none of the files judged nothing: no state is not "not controlled"
	if (!McpLocks::ReadStates(Rows, Out.Provider) || (Rows.Num() > 0 && !Rows.ContainsByPredicate([](const McpLocks::FFile& Row) { return Row.State.bKnown; })))
	{
		OutWhy = FString::Printf(TEXT("%s reported no state for any of the %d package files under %s, so nothing could be judged: check its connection and run this again."),
			*Out.Provider, Rows.Num(), *FString::Join(Roots, TEXT(", ")));
		OutCode = TEXT("SOURCE_CONTROL_UNAVAILABLE");
		return false;
	}
	// a file gone from disk that the provider no longer reported is a stale cache entry (committed or reverted since)
	Rows.RemoveAll([&Provider, &Asked](const McpLocks::FFile& Row) {
		const FSourceControlStatePtr State = Provider.GetState(Row.File, EStateCacheUsage::Use);
		return !Row.State.bOnDisk && (!State.IsValid() || State->GetTimeStamp() < Asked);
	});
	// unsaved: packages the editor holds changed
	TSet<FString> Dirty;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (It->IsDirty() && PfUnder(It->GetName(), Roots))
		{
			Dirty.Add(It->GetName());
		}
	}
	TSet<FString> NamedSet;
	for (const FString& Each : Named)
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
				if (Name != Row.Package && !FPackageName::IsScriptPackage(Name))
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
	// a named package with no file under the roots, here or on the server
	for (const FString& Each : NamedSet)
	{
		if (!KnownNames.Contains(Each))
		{
			OutWhy = FString::Printf(TEXT("%s has no file under %s here and none the provider knows there."), *Each, *FString::Join(Roots, TEXT(", "))), OutCode = TEXT("ASSET_NOT_FOUND");
			return false;
		}
	}
	return true;
}
} // namespace McpPreflight
