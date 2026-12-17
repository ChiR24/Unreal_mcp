// Copyright (c) 2025 EngineWire Contributors
// compile_rig_profile's outputs written as one step: the .dna file, the DNA asset and the skeletal mesh with every
// package its build made or changed. Each is kept as it is on disk before it is written; when a step fails, every
// earlier one is put back from what was kept (never by saving the editor's copy, which may hold unsaved edits) and read
// again to prove it, and the reply names anything that could not be.

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
#include "DNA.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "FileHelpers.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PackageTools.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <sys/stat.h>
#endif

namespace McpRig
{
namespace
{
/** The DNA asset at Path, loaded, or null. */
UDNA* LoadProfileDnaAsset(const FString& Path)
{
	return LoadObject<UDNA>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
}

/** A file as it was before a step wrote it, and the file as the step left it (Written: stamped by the write itself, or
 *  right after a save that wrote it; unset when the step wrote nothing): only a file still as this call left it is ever
 *  put back or removed again, so another writer's file or update there since stays. */
struct FKeptFile
{
	FString Path;
	bool bHad = false;
	TArray<uint8> Bytes;
	FMcpProjectFileStamp Written, Before;
	bool bUnsure = false; // a save failed and the file changed meanwhile: whether it holds this call's bytes is not known
	/** Around a save the engine writes (its own file moved into place): whether it wrote, told by the file's stamps. */
	void Saving() { Before = Path.IsEmpty() ? FMcpProjectFileStamp() : McpStampProjectFile(Path); }
	void Saved(bool bOk)
	{
		const FMcpProjectFileStamp Now = Path.IsEmpty() ? FMcpProjectFileStamp() : McpStampProjectFile(Path);
		Written = bOk ? Now : FMcpProjectFileStamp();
		bUnsure = !bOk && (Now.bValid || Before.bValid) && !(Now == Before);
	}
};

bool KeepFile(const FString& Path, FKeptFile& Out)
{
	Out.Path = Path;
	Out.bHad = !Path.IsEmpty() && FPaths::FileExists(Path);
	return !Out.bHad || FFileHelper::LoadFileToArray(Out.Bytes, *Path);
}

/** The file put back as it was and read again: true only when it now is. One still as kept is left alone, and so is
 *  one this call did not leave there (never written by it, or changed by another writer since: false, OutWhy says so).
 *  Where there was none, the file the step made is removed, reached without a link and only while it is still that
 *  file. bProjectFile: written through the project-file writer, which refuses a link put there. */
bool PutBackFile(const FKeptFile& Kept, bool bProjectFile, FString& OutWhy)
{
	if (Kept.Path.IsEmpty()) return true;
	if (Kept.bUnsure)
	{
		OutWhy = TEXT("its save failed and the file there changed meanwhile, by this call or another writer: left as it is");
		return false;
	}
	if (!Kept.bHad) return !Kept.Written.bValid || McpRemoveProjectFile(Kept.Path, Kept.Written, OutWhy);
	TArray<uint8> Now;
	if (FFileHelper::LoadFileToArray(Now, *Kept.Path) && Now == Kept.Bytes) return true;
	if (!(McpStampProjectFile(Kept.Path) == Kept.Written))
	{
		OutWhy = Kept.Written.bValid ? TEXT("another writer changed it after this call wrote it: left as it is") : TEXT("changed since it was kept, not by this call: left as it is");
		return false;
	}
	FString Error;
	const bool bWritten = bProjectFile ? McpWriteProjectFile(Kept.Path, Kept.Bytes, Error) : FFileHelper::SaveArrayToFile(Kept.Bytes, *Kept.Path);
	Now.Reset();
	return bWritten && FFileHelper::LoadFileToArray(Now, *Kept.Path) && Now == Kept.Bytes;
}

/** A package's file: the one on disk, else the one a save would write (kept as absent, so a failure removes what a
 *  save made there); empty only for a name with no file. */
FString PackageFile(const FString& PackageName)
{
	FString File;
	if (FPackageName::DoesPackageExist(PackageName, &File)) return FPaths::ConvertRelativePathToFull(File);
	return FPackageName::TryConvertLongPackageNameToFilename(PackageName, File, FPackageName::GetAssetPackageExtension()) ? FPaths::ConvertRelativePathToFull(File) : FString();
}

/** The package's file put back from Kept when it was saved over, its loaders let go first; Left names it when it is not. */
void PutBackPackageFile(UPackage* Package, const FKeptFile& Kept, const FString& Name, TArray<FString>& Left)
{
	if (Package) ResetLoaders(Package);
	FString Why;
	if (!PutBackFile(Kept, false, Why)) Left.Add(FString::Printf(TEXT("%s (its saved file%s%s)"), *Name, Why.IsEmpty() ? TEXT("") : TEXT(": "), *Why));
}
} // namespace

bool SameFileOnDisk(const FString& A, const FString& B)
{
	if (A.IsEmpty() || B.IsEmpty()) return false;
	if (FPaths::IsSamePath(A, B)) return true;
#if PLATFORM_WINDOWS
	// The volume and file index name the file itself, whichever link or path reached it.
	const auto Identity = [](const FString& Path, BY_HANDLE_FILE_INFORMATION& Info)
	{
		const HANDLE Handle = CreateFileW(*Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
		if (Handle == INVALID_HANDLE_VALUE) return false;
		const bool bGot = GetFileInformationByHandle(Handle, &Info) != 0;
		CloseHandle(Handle);
		return bGot;
	};
	BY_HANDLE_FILE_INFORMATION InfoA, InfoB;
	return Identity(A, InfoA) && Identity(B, InfoB) && InfoA.dwVolumeSerialNumber == InfoB.dwVolumeSerialNumber && InfoA.nFileIndexHigh == InfoB.nFileIndexHigh &&
		InfoA.nFileIndexLow == InfoB.nFileIndexLow;
#else
	// The device and inode name the file itself, whichever hard link or symbolic link reached it.
	struct stat StatA, StatB;
	return stat(TCHAR_TO_UTF8(*A), &StatA) == 0 && stat(TCHAR_TO_UTF8(*B), &StatB) == 0 && StatA.st_dev == StatB.st_dev && StatA.st_ino == StatB.st_ino;
#endif
}

bool CanReplaceDnaAsset(const FString& AssetPath, FString& Code, FString& Why)
{
	UDNA* Existing = LoadProfileDnaAsset(AssetPath);
	if (Existing && !Existing->GetDNAReader().IsValid())
	{
		Code = TEXT("ASSET_EXISTS");
		Why = FString::Printf(TEXT("%s is a DNA asset holding no DNA data, which a failed write could not give back; give another output path. Nothing was changed."), *AssetPath);
		return false;
	}
	return true;
}

bool CanRebuildMesh(const FString& MeshPath, FString& Code, FString& Why)
{
	const USkeletalMesh* Mesh = FindObject<USkeletalMesh>(nullptr, *(MeshPath + TEXT(".") + FPackageName::GetShortName(MeshPath)));
	TArray<const UPackage*> Kept = {FindPackage(nullptr, *MeshPath), FindPackage(nullptr, *(MeshPath + TEXT("_DNA")))};
	if (Mesh && Mesh->GetSkeleton()) Kept.Add(Mesh->GetSkeleton()->GetOutermost());
	for (const UPackage* Package : Kept)
	{
		if (!Package || !Package->IsDirty()) continue;
		Code = TEXT("UNSAVED_CHANGES");
		Why = FString::Printf(TEXT("%s has unsaved changes, which a failed compile could not keep (the mesh is read back from disk then): save or revert it first. Nothing was changed."), *Package->GetName());
		return false;
	}
	return true;
}

TSet<FString> DirtyPackageNames()
{
	TArray<UPackage*> Dirty;
	FEditorFileUtils::GetDirtyContentPackages(Dirty);
	TSet<FString> Names;
	for (const UPackage* Package : Dirty) Names.Add(Package->GetName());
	return Names;
}

TSet<FString> LoadedPackageNames()
{
	TSet<FString> Names;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (It->GetName().StartsWith(TEXT("/Game/"))) Names.Add(It->GetName());
	}
	return Names;
}

TArray<FString> PackagesChangedSince(const TSet<FString>& Before, const FString& First)
{
	TArray<FString> Changed;
	for (const FString& Name : DirtyPackageNames())
	{
		if (!Before.Contains(Name) && Name != First && Name.StartsWith(TEXT("/Game/"))) Changed.Add(Name);
	}
	Changed.Sort();
	if (FindPackage(nullptr, *First)) Changed.Insert(First, 0);
	return Changed;
}

FString PutBackPackages(const TArray<FString>& Names, const TSet<FString>& Saved, const TSet<FString>& LoadedBefore)
{
	TArray<UPackage*> Reload;
	TArray<FString> Left;
	for (const FString& Name : Names)
	{
		UPackage* Package = FindPackage(nullptr, *Name);
		if (!Saved.Contains(Name) && LoadedBefore.Contains(Name))
		{
			// In the editor before this call, with no saved file to read back: never deleted, and named.
			Left.Add(FString::Printf(TEXT("%s (in the editor before this call with no saved file to read back: left as the build changed it)"), *Name));
			continue;
		}
		if (!Saved.Contains(Name))
		{
			// Made by this call: removed.
			if (Package && !McpSafeOperations::McpDeleteAssetAndFile(Name)) Left.Add(FString::Printf(TEXT("%s (made by this call, could not be deleted)"), *Name));
			continue;
		}
		if (Package) Reload.Add(Package);
	}
	// The rest read back from disk, as they were saved: the editor drops what the build changed in them. The call tells
	// only whether any was read back, so each is confirmed: a new package at its name with nothing unsaved in it (or
	// none left in the editor at all); any other is named.
	TArray<TPair<FString, TWeakObjectPtr<UPackage>>> Before;
	for (UPackage* Package : Reload) Before.Emplace(Package->GetName(), Package);
	FText Error;
	if (Reload.Num()) UPackageTools::ReloadPackages(Reload, Error, EReloadPackagesInteractionMode::AssumePositive);
	bool bUnread = false;
	for (const TPair<FString, TWeakObjectPtr<UPackage>>& Was : Before)
	{
		const UPackage* Now = FindPackage(nullptr, *Was.Key);
		if (!Now || (Now != Was.Value.Get() && !Now->IsDirty())) continue;
		Left.Add(FString::Printf(TEXT("%s (not read back from disk: the editor keeps what the build changed in it)"), *Was.Key));
		bUnread = true;
	}
	if (bUnread && !Error.IsEmpty()) Left.Add(FString::Printf(TEXT("the editor said: %s"), *Error.ToString().TrimStartAndEnd().Replace(TEXT("\n"), TEXT(" "))));
	return FString::Join(Left, TEXT(", "));
}

UDNA* WriteProfileOutputs(const FProfileOutputs& Out, const TSharedPtr<IDNAReader>& Written, const TArray<uint8>& Bytes, bool& bOutReplaced, FString& Code, FString& Why)
{
	if (!CanReplaceDnaAsset(Out.AssetPath, Code, Why)) return nullptr;
	// What each step changes is kept first, as it is on disk, to put back.
	UDNA* Asset = LoadProfileDnaAsset(Out.AssetPath);
	const bool bNew = Asset == nullptr;
	bOutReplaced = !bNew;
	TSharedPtr<IDNAReader> OldReader = Asset ? Asset->GetDNAReader() : nullptr;
	const FDNAConfig OldConfig = Asset ? Asset->DNAConfig : FDNAConfig();
	const bool bOldCooking = Asset ? Asset->bUseOptimizedCooking : true;
	const bool bWasDirty = Asset && Asset->GetOutermost()->IsDirty();
	FKeptFile DnaFile, AssetFile;
	TMap<FString, FKeptFile> MeshFiles;
	bool bKept = KeepFile(Out.FileAbs, DnaFile) && KeepFile(bNew ? FString() : PackageFile(Out.AssetPath), AssetFile);
	for (const FString& Name : Out.MeshPackages) bKept = KeepFile(PackageFile(Name), MeshFiles.Add(Name)) && bKept;
	TArray<FString> MeshSaved;
	bool bFileTouched = false, bAssetTouched = false, bAssetSaved = false;
	// Puts back what the steps before the failing one wrote, each proved, and names what could not be.
	const auto Fail = [&](const FString& Message, const FString& ErrorCode) -> UDNA*
	{
		TArray<FString> Left;
		TSet<FString> WereSaved;
		for (const TPair<FString, FKeptFile>& Kept : MeshFiles)
		{
			if (Kept.Value.bHad) WereSaved.Add(Kept.Key);
		}
		for (const FString& Name : MeshSaved)
		{
			// The file it had written back; one a package in the editor before this call had not removed again (a package
			// this call made goes with its file below).
			const FKeptFile& Kept = MeshFiles[Name];
			if (Kept.bHad || Out.LoadedBefore.Contains(Name)) PutBackPackageFile(FindPackage(nullptr, *Name), Kept, Name, Left);
		}
		const FString Mesh = Out.MeshPackages.Num() ? PutBackPackages(Out.MeshPackages, WereSaved, Out.LoadedBefore) : FString();
		if (!Mesh.IsEmpty()) Left.Add(Mesh);
		if (bAssetTouched && bNew && !McpSafeOperations::McpDeleteAssetAndFile(Out.AssetPath)) Left.Add(Out.AssetPath + TEXT(" (made by this call, could not be deleted)"));
		if (bAssetTouched && !bNew)
		{
			// The editor's copy as it was (unsaved edits too), and on disk the file as it was: never the editor's copy saved.
			Asset->SetDNAReader(OldReader, EDNACopyPolicy::Alias);
			Asset->DNAConfig = OldConfig;
			Asset->bUseOptimizedCooking = bOldCooking;
			if (bAssetSaved) PutBackPackageFile(Asset->GetOutermost(), AssetFile, Out.AssetPath, Left);
			Asset->GetOutermost()->SetDirtyFlag(bWasDirty);
		}
		FString FileWhy;
		if (bFileTouched && !PutBackFile(DnaFile, true, FileWhy)) Left.Add(FileWhy.IsEmpty() ? Out.FilePath : FString::Printf(TEXT("%s (%s)"), *Out.FilePath, *FileWhy));
		Code = ErrorCode;
		const bool bTouched = bFileTouched || Out.MeshPackages.Num() > 0;
		Why = Left.Num() ? FString::Printf(TEXT("%s; these could not be put back as they were and need recovering: %s."), *Message, *FString::Join(Left, TEXT(", ")))
			: FString::Printf(TEXT("%s%s."), *Message, bTouched ? TEXT("; everything this call had written or rebuilt was put back as it was saved, and read back") : TEXT(""));
		return nullptr;
	};
	if (!bKept) return Fail(TEXT("an output's file is there and could not be read to keep"), TEXT("WRITE_FAILED"));
	// The file first, through the project-file writer (a link put at the path since it was checked is refused), and
	// never over the source DNA, whatever path or link names it now.
	if (SameFileOnDisk(Out.FileAbs, Out.SourceFile))
		return Fail(FString::Printf(TEXT("dnaFile %s is now the file this compile reads from; give another dnaFile"), *Out.FilePath), TEXT("INVALID_ARGUMENT"));
	bFileTouched = true;
	FString WriteError;
	// The write names the file it left (where none was, only one it made: a file put there since is refused and stays).
	const bool bWritten = McpWriteProjectFileStamped(Out.FileAbs, Bytes, !DnaFile.bHad, DnaFile.Written, WriteError);
	if (!bWritten)
	{
		WriteError.RemoveFromEnd(TEXT("."));
		return Fail(WriteError, TEXT("WRITE_FAILED"));
	}
	// Then the DNA asset: the one there, replaced in place, or a new one.
	if (bNew)
	{
		FString MadeCode, MadeWhy;
		Asset = McpNewObjectInNewPackage<UDNA>(Out.AssetPath, FName(*FPackageName::GetShortName(Out.AssetPath)), MadeWhy, MadeCode);
		if (!Asset) return Fail(MadeWhy, MadeCode);
	}
	bAssetTouched = true;
	// The dedicated DNA asset cooks RigLogic's initialized state rather than the DNA to initialize it from. The asset is
	// saved here, so no undo step is opened for it: undo would not take back what is on disk.
	Asset->bUseOptimizedCooking = true;
	Asset->SetDNAReader(Written);
	Asset->MarkPackageDirty();
	AssetFile.Saving();
	const bool bAssetWritten = McpSafeOperations::McpSafeAssetSave(Asset);
	AssetFile.Saved(bAssetWritten);
	if (!bAssetWritten) return Fail(FString::Printf(TEXT("%s could not be saved"), *Out.AssetPath), TEXT("SAVE_FAILED"));
	bAssetSaved = true;
	// Last the mesh, built before this step began, with every package its build made or changed (its skeleton, the DNA
	// asset it carries): the mesh's own package last, so it never names one that is not saved.
	for (int32 I = Out.MeshPackages.Num() - 1; I >= 0; --I)
	{
		const FString& Name = Out.MeshPackages[I];
		UPackage* Package = FindPackage(nullptr, *Name);
		MeshSaved.Add(Name);
		MeshFiles[Name].Saving();
		const bool bMeshWritten = Package && McpSafeOperations::McpSafeAssetSave(Package);
		MeshFiles[Name].Saved(bMeshWritten);
		if (!bMeshWritten) return Fail(FString::Printf(TEXT("%s could not be saved"), *Name), TEXT("SAVE_FAILED"));
	}
	return Asset;
}
} // namespace McpRig
#endif
