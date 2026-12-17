// Copyright (c) 2025 EngineWire Contributors
// compile_rig_profile's outputs written as one step: the .dna file, the DNA asset and the skeletal mesh with every
// package its build made or changed. Each is kept as it is on disk before it is written; when a step fails, every
// earlier one is put back from what was kept (never by saving the editor's copy, which may hold unsaved edits) and read
// again to prove it, and the reply names anything that could not be. Only a file this call is shown to have left is
// ever put back or removed: its own write stamps the .dna file, and a package's file is this call's only when the hash
// the save gave the package is the one in the file's header, read through the open its stamp is taken from. The put
// back and the removal compare and change the file as one step (McpReplaceProjectFile, McpRemoveProjectFile).

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
#include "Core/Compatibility/McpPackageCompat.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "DNA.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "FileHelpers.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PackageTools.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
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

/** The stamp of the package file at Path when it is the file the package's last save wrote: the hash that save gave
 *  the package is the one in the file's header, read through the open the stamp is taken from (so an independent save
 *  that replaced the file since is never taken for this call's). Unset when it is not, or cannot be shown. */
FMcpProjectFileStamp SavedStamp(const FString& Path, const UPackage* Package)
{
	TArray<uint8> Head;
	FMcpProjectFileStamp Stamp;
	FString Error;
	if (!Package || !McpReadProjectFile(Path, Head, Stamp, Error, 1 << 20) || !Stamp.bValid) return FMcpProjectFileStamp();
	return McpPackageFileIsLastSave(Head, *Package) ? Stamp : FMcpProjectFileStamp();
}

/** A file as it was before a step wrote it (its bytes and stamp, read through one open), and the file as the step left
 *  it (Written: stamped by the write itself, or by a save shown to be this call's; unset when the step wrote nothing).
 *  Only a file still as this call left it is ever put back or removed, so another writer's file or update stays. */
struct FKeptFile
{
	FString Path;
	bool bHad = false;
	TArray<uint8> Bytes;
	FMcpProjectFileStamp Kept, Written, BeforeSave;
	bool bUnsure = false;   // a save failed and the file changed meanwhile: whether it holds this call's bytes is not known
	bool bUnproved = false; // a save succeeded, but the file there now cannot be shown to be the one it wrote
	/** Around a save the engine writes (its own file moved into place): whether it wrote, and what. Before it: false
	 *  when the file there is no longer Was (none there both times counts as the same), so the save never displaces an
	 *  update another writer made since the file was kept (one made between this check and the engine's own move into
	 *  place is not seen: the engine's save replaces whatever is there). */
	bool Saving(const FMcpProjectFileStamp& Was)
	{
		BeforeSave = Path.IsEmpty() ? FMcpProjectFileStamp() : McpStampProjectFile(Path);
		return Path.IsEmpty() || BeforeSave == Was || (!BeforeSave.bValid && !Was.bValid);
	}
	void Saved(bool bOk, const UPackage* Package)
	{
		if (Path.IsEmpty()) return;
		Written = bOk ? SavedStamp(Path, Package) : FMcpProjectFileStamp();
		bUnproved = bOk && !Written.bValid;
		const FMcpProjectFileStamp Now = bOk ? Written : McpStampProjectFile(Path);
		bUnsure = !bOk && (Now.bValid || BeforeSave.bValid) && !(Now == BeforeSave);
	}
};

bool KeepFile(const FString& Path, FKeptFile& Out, FString& OutWhy)
{
	Out.Path = Path;
	if (Path.IsEmpty()) return true;
	const bool bRead = McpReadProjectFile(Path, Out.Bytes, Out.Kept, OutWhy);
	Out.bHad = Out.Kept.bValid;
	return bRead;
}

/** The file put back as it was and read again: true only when it now is, or when this call left nothing there. One
 *  this call is not shown to have left (another writer's file, or an update since) stays as it is: false, OutWhy says
 *  so. Where there was none, the file the step made is removed while it is still that file. */
bool PutBackFile(const FKeptFile& Kept, FString& OutWhy)
{
	if (Kept.bUnsure) OutWhy = TEXT("its save failed and the file there changed meanwhile, by this call or another writer: left as it is");
	if (Kept.bUnproved) OutWhy = TEXT("it was saved, but the file there now cannot be shown to be the one this call saved (another writer may have saved over it): left as it is");
	if (Kept.bUnsure || Kept.bUnproved) return false;
	if (Kept.Path.IsEmpty() || !Kept.Written.bValid) return true;
	if (!Kept.bHad) return McpRemoveProjectFile(Kept.Path, Kept.Written, OutWhy);
	FMcpProjectFileStamp Restored;
	if (!McpReplaceProjectFile(Kept.Path, Kept.Bytes, Kept.Written, Restored, OutWhy)) return false;
	TArray<uint8> Now;
	FMcpProjectFileStamp Read;
	return McpReadProjectFile(Kept.Path, Now, Read, OutWhy) && Read == Restored && Now == Kept.Bytes;
}

/** A package this call made let go from the editor without touching any file (its file, when this call saved one, is
 *  removed before through PutBackFile, and only while it is that file): its assets leave the registry, which then reads
 *  the folder again, so a file another writer put at the name is listed. True when it is gone from the editor. */
bool UnloadMadePackage(UPackage* Package)
{
	if (!Package) return true;
	const FString Name = Package->GetName();
	TArray<UObject*> Objects;
	GetObjectsWithPackage(Package, Objects, MCP_GET_OBJECTS_NO_NESTED);
	for (UObject* Object : Objects)
	{
		if (Object && Object->IsAsset()) FAssetRegistryModule::AssetDeleted(Object);
	}
	FText Error;
	UPackageTools::UnloadPackages({Package}, Error, true);
	McpSafeOperations::ScanPathSynchronous(FPaths::GetPath(Name), false);
	return FindPackage(nullptr, *Name) == nullptr;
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
	if (!PutBackFile(Kept, Why)) Left.Add(FString::Printf(TEXT("%s (its saved file%s%s)"), *Name, Why.IsEmpty() ? TEXT("") : TEXT(": "), *Why));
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

FString PutBackPackages(const TArray<FString>& Names, const TSet<FString>& Saved, const TSet<FString>& LoadedBefore, TFunctionRef<bool(const FString&, FString&)> RemoveMadeFile)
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
			// Made by this call: the file it saved removed while it is that file, never by the package's name, then the
			// package let go from the editor.
			FString Why;
			if (!RemoveMadeFile(Name, Why)) Left.Add(FString::Printf(TEXT("%s (made by this call; its saved file: %s)"), *Name, *Why));
			if (!UnloadMadePackage(Package)) Left.Add(FString::Printf(TEXT("%s (made by this call, still in the editor)"), *Name));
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
	FString KeepWhy;
	bool bKept = KeepFile(Out.FileAbs, DnaFile, KeepWhy) && KeepFile(PackageFile(Out.AssetPath), AssetFile, KeepWhy);
	for (const FString& Name : Out.MeshPackages) bKept = KeepFile(PackageFile(Name), MeshFiles.Add(Name), KeepWhy) && bKept;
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
		const auto RemoveMeshFile = [&MeshFiles](const FString& Name, FString& Why) { return PutBackFile(MeshFiles[Name], Why); };
		const FString Mesh = Out.MeshPackages.Num() ? PutBackPackages(Out.MeshPackages, WereSaved, Out.LoadedBefore, RemoveMeshFile) : FString();
		if (!Mesh.IsEmpty()) Left.Add(Mesh);
		FString AssetWhy;
		if (bAssetTouched && bNew && !PutBackFile(AssetFile, AssetWhy)) Left.Add(FString::Printf(TEXT("%s (made by this call; its saved file: %s)"), *Out.AssetPath, *AssetWhy));
		if (bAssetTouched && bNew && !UnloadMadePackage(Asset ? Asset->GetOutermost() : nullptr)) Left.Add(Out.AssetPath + TEXT(" (made by this call, still in the editor)"));
		if (bAssetTouched && !bNew)
		{
			// The editor's copy as it was (unsaved edits too), and on disk the file as it was: never the editor's copy saved.
			Asset->SetDNAReader(OldReader, EDNACopyPolicy::Alias);
			Asset->DNAConfig = OldConfig;
			Asset->bUseOptimizedCooking = bOldCooking;
			if (bAssetSaved || AssetFile.bUnsure) PutBackPackageFile(Asset->GetOutermost(), AssetFile, Out.AssetPath, Left);
			Asset->GetOutermost()->SetDirtyFlag(bWasDirty);
		}
		FString FileWhy;
		if (bFileTouched && !PutBackFile(DnaFile, FileWhy)) Left.Add(FileWhy.IsEmpty() ? Out.FilePath : FString::Printf(TEXT("%s (%s)"), *Out.FilePath, *FileWhy));
		// A write that put nothing there has nothing to undo, but may have left the file that was there beside its name
		// (another file put at the name meanwhile): what is at the name must still be the file kept.
		else if (bFileTouched && DnaFile.bHad && !DnaFile.Written.bValid && !(McpStampProjectFile(Out.FileAbs) == DnaFile.Kept))
			Left.Add(FString::Printf(TEXT("%s (what is at its name now is not the file there before this call; the start of this answer says where that one is)"), *Out.FilePath));
		Code = ErrorCode;
		const bool bTouched = bFileTouched || Out.MeshPackages.Num() > 0;
		Why = Left.Num() ? FString::Printf(TEXT("%s; these could not be put back as they were and need recovering: %s."), *Message, *FString::Join(Left, TEXT(", ")))
			: FString::Printf(TEXT("%s%s."), *Message, bTouched ? TEXT("; everything this call had written or rebuilt was put back as it was saved, and read back") : TEXT(""));
		return nullptr;
	};
	if (!bKept)
	{
		KeepWhy.RemoveFromEnd(TEXT("."));
		return Fail(FString::Printf(TEXT("an output's file could not be kept to put back (%s)"), *KeepWhy), TEXT("WRITE_FAILED"));
	}
	// The file first, through the project-file writer (a link put at the path since it was checked is refused), and
	// never over the source DNA, whatever path or link names it now.
	if (SameFileOnDisk(Out.FileAbs, Out.SourceFile))
		return Fail(FString::Printf(TEXT("dnaFile %s is now the file this compile reads from; give another dnaFile"), *Out.FilePath), TEXT("INVALID_ARGUMENT"));
	bFileTouched = true;
	FString WriteError;
	// The write names the file it left, and writes only over the file kept (where none was, only where none is): a file
	// put there or changed since it was kept is refused and stays.
	const bool bWritten = McpReplaceProjectFile(Out.FileAbs, Bytes, DnaFile.Kept, DnaFile.Written, WriteError);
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
	const auto SavedSince = [](const FString& Name) { return FString::Printf(TEXT("%s was saved by another writer since this compile kept it, so it was not saved over"), *Name); };
	if (!AssetFile.Saving(AssetFile.Kept)) return Fail(SavedSince(Out.AssetPath), TEXT("ASSET_CHANGED"));
	const bool bAssetWritten = McpSafeOperations::McpSafeAssetSave(Asset);
	AssetFile.Saved(bAssetWritten, Asset->GetOutermost());
	if (!bAssetWritten) return Fail(FString::Printf(TEXT("%s could not be saved"), *Out.AssetPath), TEXT("SAVE_FAILED"));
	bAssetSaved = true;
	// Last the mesh, built before this step began, with every package its build made or changed (its skeleton, the DNA
	// asset it carries): the mesh's own package last, so it never names one that is not saved.
	for (int32 I = Out.MeshPackages.Num() - 1; I >= 0; --I)
	{
		const FString& Name = Out.MeshPackages[I];
		UPackage* Package = FindPackage(nullptr, *Name);
		// The file as kept, or as the asset's save above left it when it is that file.
		FKeptFile& File = MeshFiles[Name];
		if (!File.Saving(File.Path == AssetFile.Path ? AssetFile.Written : File.Kept)) return Fail(SavedSince(Name), TEXT("ASSET_CHANGED"));
		MeshSaved.Add(Name);
		const bool bMeshWritten = Package && McpSafeOperations::McpSafeAssetSave(Package);
		MeshFiles[Name].Saved(bMeshWritten, Package);
		if (!bMeshWritten) return Fail(FString::Printf(TEXT("%s could not be saved"), *Name), TEXT("SAVE_FAILED"));
	}
	return Asset;
}
} // namespace McpRig
#endif
