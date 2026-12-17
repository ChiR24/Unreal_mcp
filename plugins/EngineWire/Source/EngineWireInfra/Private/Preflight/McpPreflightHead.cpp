// Copyright (c) 2025 EngineWire Contributors
//
// A package's head revision as the server has it (McpPreflight.h), read off a fetched file without loading it: the
// package file summary, the name table, the import table (the outermost imports are the packages it imports) and the
// soft package references. Subversion's provider reads a working copy file's history only up to the copy's own
// revision (svn log on a working copy path), so a file behind the server is exported at HEAD through the svn command
// line instead, as a plain process a worker thread runs and ends at the call's deadline.

#include "Preflight/McpPreflight.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/ArchiveProxy.h"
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

FString SvnCommandLine()
{
	// looked up on each call: the PATH as it is now (a command line installed or taken away since counts)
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

bool SvnHeadReferences(const FString& Svn, const FString& File, const FString& Folder, double Seconds, TArray<FString>& OutDeps, FString& OutWhy)
{
	if (Svn.IsEmpty())
	{
		OutWhy = TEXT("it is behind the server, and no svn command line is on the PATH to read the head with");
		return false;
	}
	const FString To = FPaths::CreateTempFilename(*Folder, TEXT("Head"), *FPaths::GetExtension(File, true));
	FString Output;
	int32 Code = -1;
	const bool bInTime = McpLocks::RunWithTimeLimit(Svn, FString::Printf(TEXT("export --non-interactive --force -q -r HEAD \"%s\" \"%s\""), *File, *To), Seconds, Output, Code);
	bool bRead = false;
	if (bInTime && (Code != 0 || !FPaths::FileExists(To)))
	{
		OutWhy = FString::Printf(TEXT("svn export of its head failed (%d): %s"), Code, *Output.TrimStartAndEnd());
	}
	else if (bInTime)
	{
		bRead = PackageReferences(To, OutDeps, OutWhy);
	}
	IFileManager::Get().Delete(*To, false, true, true);
	return bRead;
}

FString HeadsFolder()
{
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Preflight"));
	IFileManager::Get().MakeDirectory(*Folder, true);
	return Folder;
}
} // namespace McpPreflight
