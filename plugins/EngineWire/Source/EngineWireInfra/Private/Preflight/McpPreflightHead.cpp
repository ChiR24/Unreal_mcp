// Copyright (c) 2025 EngineWire Contributors
//
// A package's head revision as the server has it (McpPreflight.h): the provider's newest history entry is fetched to a
// temporary file, and its references are read off the file without loading it: the package file summary, the name
// table, the import table (the outermost imports are the packages it imports) and the soft package references.
// Subversion's provider reads a working copy file's history only up to the copy's own revision (svn log on a working
// copy path), so a file behind the server is exported at HEAD through the svn command line instead.

#include "Preflight/McpPreflight.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/ArchiveProxy.h"
#include "SourceControlOperations.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageFileSummary.h"

namespace McpPreflight
{
namespace
{
/** Names read through the package's own name table, as its linker reads them. */
class FPfNames : public FArchiveProxy
{
public:
	FPfNames(FArchive& Inner, const TArray<FName>& InNames) : FArchiveProxy(Inner), Names(InNames) {}
	virtual FArchive& operator<<(FName& Value) override
	{
		int32 Index = 0, Number = 0;
		InnerArchive << Index << Number;
		if (!Names.IsValidIndex(Index))
		{
			SetError();
			Value = NAME_None;
			return *this;
		}
		Value = FName(Names[Index], Number);
		return *this;
	}
	using FArchiveProxy::operator<<;

private:
	const TArray<FName>& Names;
};

FString PfFindSvn()
{
	TArray<FString> Dirs;
	FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")).ParseIntoArray(Dirs, FPlatformMisc::GetPathVarDelimiter());
	for (const FString& Dir : Dirs)
	{
		for (const TCHAR* Name : {TEXT("svn"), TEXT("svn.exe")})
		{
			const FString Path = FPaths::Combine(Dir, Name);
			if (FPaths::FileExists(Path))
			{
				return Path;
			}
		}
	}
	return FString();
}

/** The file at the server's HEAD through `svn export`; false with OutWhy. */
bool PfSvnHead(const FString& File, const FString& To, FString& OutWhy)
{
	static const FString Svn = PfFindSvn();
	if (Svn.IsEmpty())
	{
		OutWhy = TEXT("it is behind the server, and no svn command line is on the PATH to read the head with");
		return false;
	}
	int32 Code = 0;
	FString StdOut, StdErr;
	FPlatformProcess::ExecProcess(*Svn, *FString::Printf(TEXT("export --non-interactive --force -q -r HEAD \"%s\" \"%s\""), *File, *To), &Code, &StdOut, &StdErr);
	if (Code != 0 || !FPaths::FileExists(To))
	{
		OutWhy = FString::Printf(TEXT("svn export of its head failed (%d): %s"), Code, *StdErr.TrimStartAndEnd());
		return false;
	}
	return true;
}
} // namespace

bool PackageReferences(const FString& Filename, TArray<FString>& Out, FString& OutWhy)
{
	const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Filename));
	if (!Reader)
	{
		OutWhy = TEXT("the file could not be opened");
		return false;
	}
	FPackageFileSummary Summary;
	*Reader << Summary;
	if (Reader->IsError() || Summary.Tag != PACKAGE_FILE_TAG || Summary.NameCount < 0 || Summary.ImportCount < 0)
	{
		OutWhy = TEXT("not an uncooked package file");
		return false;
	}
	Reader->SetUEVer(Summary.GetFileVersionUE());
	Reader->SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
	Reader->SetCustomVersions(Summary.GetCustomVersionContainer());
	TArray<FName> Names;
	Reader->Seek(Summary.NameOffset);
	for (int32 Index = 0; Index < Summary.NameCount && !Reader->IsError(); ++Index)
	{
		FNameEntrySerialized Entry(ENAME_LinkerConstructor);
		*Reader << Entry;
		Names.Add(FName(Entry));
	}
	FPfNames Ar(*Reader, Names);
	Ar.SetUEVer(Summary.GetFileVersionUE());
	Ar.SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
	Ar.SetCustomVersions(Summary.GetCustomVersionContainer());
	TSet<FString> Seen;
	Reader->Seek(Summary.ImportOffset);
	for (int32 Index = 0; Index < Summary.ImportCount && !Ar.IsError(); ++Index)
	{
		FObjectImport Import;
		Ar << Import;
		const FString Name = Import.ObjectName.ToString();
		if (Import.OuterIndex.IsNull() && Import.ClassName == NAME_Package && !FPackageName::IsScriptPackage(Name) && !Seen.Contains(Name))
		{
			Seen.Add(Name), Out.Add(Name);
		}
	}
	if (Summary.SoftPackageReferencesCount > 0 && Summary.SoftPackageReferencesOffset > 0)
	{
		Reader->Seek(Summary.SoftPackageReferencesOffset);
		for (int32 Index = 0; Index < Summary.SoftPackageReferencesCount && !Ar.IsError(); ++Index)
		{
			FName Soft;
			Ar << Soft;
			const FString Name = Soft.ToString();
			if (!Seen.Contains(Name) && FPackageName::IsValidLongPackageName(Name))
			{
				Seen.Add(Name), Out.Add(Name);
			}
		}
	}
	if (Ar.IsError() || Reader->IsError())
	{
		OutWhy = TEXT("its tables could not be read");
		return false;
	}
	return true;
}

void ReadHeads(FRead& Read)
{
	TArray<FString> Files;
	for (const FPackage& P : Read.Packages)
	{
		if (P.bDiffers)
		{
			Files.Add(P.File.File);
		}
	}
	if (Files.IsEmpty())
	{
		return;
	}
	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> Update = ISourceControlOperation::Create<FUpdateStatus>();
	Update->SetUpdateHistory(true);
	Provider.Execute(Update, Files, EConcurrency::Synchronous);
	const FString Temp = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Preflight"));
	IFileManager::Get().MakeDirectory(*Temp, true);
	for (FPackage& P : Read.Packages)
	{
		if (!P.bDiffers)
		{
			continue;
		}
		FString Fetched = Temp / FString::Printf(TEXT("%s.head%s"), *FPaths::GetBaseFilename(P.File.File), *FPaths::GetExtension(P.File.File, true));
		IFileManager::Get().Delete(*Fetched, false, true, true);
		if (Read.Provider == TEXT("Subversion") && !P.File.State.bCurrent)
		{
			if (!PfSvnHead(P.File.File, Fetched, P.HeadWhy))
			{
				continue;
			}
		}
		else
		{
			const FSourceControlStatePtr State = Provider.GetState(P.File.File, EStateCacheUsage::Use);
			const TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> Head = State.IsValid() && State->GetHistorySize() > 0 ? State->GetHistoryItem(0) : nullptr;
			if (!Head.IsValid())
			{
				P.HeadWhy = TEXT("the provider gave no history for it");
				continue;
			}
			if (!Head->Get(Fetched, EConcurrency::Synchronous) || !FPaths::FileExists(Fetched))
			{
				P.HeadWhy = FString::Printf(TEXT("revision %s could not be fetched"), *Head->GetRevision());
				continue;
			}
		}
		P.bHeadRead = PackageReferences(Fetched, P.HeadDeps, P.HeadWhy);
		P.HeadDeps.Remove(P.Package);
		IFileManager::Get().Delete(*Fetched, false, true, true);
	}
}
} // namespace McpPreflight
