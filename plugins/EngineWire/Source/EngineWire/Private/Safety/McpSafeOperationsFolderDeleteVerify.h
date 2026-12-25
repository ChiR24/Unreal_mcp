#pragma once

#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsDeleteCompilation.h"

#include "HAL/PlatformFileManager.h"

namespace McpSafeOperations
{

namespace FolderDeleteInternal
{

inline bool OnlyRegisteredFiles(const FString& Folder, const TArray<FAssetData>& Assets, TArray<FString>* Remaining)
{
    FString Directory;
    if (!FPackageName::TryConvertLongPackageNameToFilename(Folder, Directory)) return false;
    TSet<FString> Expected;
    for (const FAssetData& Asset : Assets)
    {
        FString File;
        if (FPackageName::DoesPackageExist(Asset.PackageName.ToString(), &File)) Expected.Add(FPaths::ConvertRelativePathToFull(File));
    }
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), true, false, false);
    Files.RemoveAll([&Expected](const FString& File) { return Expected.Contains(FPaths::ConvertRelativePathToFull(File)); });
    if (Files.IsEmpty()) return true;
    UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpSafeDeleteFolder: '%s' holds %d files that are no assets (%s), which no delete brings back: take them out first, or delete its assets by name. Nothing was deleted."),
        *Folder, Files.Num(), *FPaths::GetCleanFilename(Files[0]));
    for (const FString& File : Files)
    {
        if (Remaining) Remaining->Add(Folder / FPaths::GetCleanFilename(File));
    }
    return false;
}

inline void RemoveRegistryPathsAndDirectory(const FString& FolderPath, IAssetRegistry& AssetRegistry)
{
    TArray<FString> SubPathsToRemove;
    AssetRegistry.GetSubPaths(FolderPath, SubPathsToRemove, true);
    SubPathsToRemove.Sort([](const FString& A, const FString& B)
    {
        return A.Len() > B.Len();
    });
    for (const FString& SubPath : SubPathsToRemove)
    {
        AssetRegistry.RemovePath(SubPath);
    }
    AssetRegistry.RemovePath(FolderPath);

    FString LocalPath;
    if (FPackageName::TryConvertLongPackageNameToFilename(FolderPath, LocalPath))
    {
        IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
        if (PlatformFile.DirectoryExists(*LocalPath))
        {
            // A file created after preflight, or left by a failed delete, is never ours to remove.
            TArray<FString> Folders;
            IFileManager::Get().FindFilesRecursive(Folders, *LocalPath, TEXT("*"), false, true, false);
            Folders.Sort([](const FString& A, const FString& B) { return A.Len() > B.Len(); });
            for (const FString& Empty : Folders) PlatformFile.DeleteDirectory(*Empty);
            PlatformFile.DeleteDirectory(*LocalPath);
        }
    }
}

// A registry entry is left in the folder while its file is on disk or its asset is loaded and alive (an
// unsaved one counted as deleted before, and the caller was told success); an entry whose object is already
// marked for collection and whose file is gone is only stale.
inline bool IsLeftInFolder(const FAssetData& Asset)
{
    const FString ObjectPath = MCP_ASSET_DATA_GET_SOFT_PATH(Asset);
    return McpPackageHasBackingFile(Asset.PackageName.ToString())
        || (!ObjectPath.IsEmpty() && IsValid(FindObject<UObject>(nullptr, *ObjectPath)));
}

// Stale entries have nothing left to delete. An actor deleted in an open map keeps its entry after the map's save
// removed its file (McpIsDeletedInMemory): handed to the engine delete, its object was already dead (an ensure in
// ForceDeleteObjects) and the delete of the folder failed; it goes from the registry once it is collected. An entry
// with no object in memory and no file is one the registry has not caught up with: its missing file is scanned.
inline void LeaveOutStaleEntries(TArray<FAssetData>& Assets, IAssetRegistry& AssetRegistry)
{
    TArray<FString> MissingFiles;
    const int32 Stale = Assets.RemoveAll([&MissingFiles](const FAssetData& Asset)
    {
        if (IsLeftInFolder(Asset))
        {
            return false;
        }
        if (McpIsDeletedInMemory(Asset))
        {
            return true;
        }
        FString Filename;
        for (const FString& Extension : {FPackageName::GetAssetPackageExtension(), FPackageName::GetMapPackageExtension()})
        {
            if (FPackageName::TryConvertLongPackageNameToFilename(Asset.PackageName.ToString(), Filename, Extension))
            {
                MissingFiles.Add(FPaths::ConvertRelativePathToFull(Filename));
            }
        }
        return true;
    });
    if (MissingFiles.Num() > 0)
    {
        AssetRegistry.ScanModifiedAssetFiles(MissingFiles);
    }
    if (Stale > 0)
    {
        UE_LOG(LogMcpSafeOperations, Log, TEXT("McpSafeDeleteFolder: %d stale registry entries (file gone, object dead) left out"), Stale);
    }
}

// OutRemaining names the entries left in the folder.
inline bool VerifyFolderDeleted(const FString& FolderPath, IAssetRegistry& AssetRegistry, TArray<FString>* OutRemaining = nullptr)
{
    FARFilter RemainingFilter;
    RemainingFilter.PackagePaths.Add(FName(*FolderPath));
    RemainingFilter.bRecursivePaths = true;

    TArray<FAssetData> RemainingAssets;
    AssetRegistry.GetAssets(RemainingFilter, RemainingAssets);

    TArray<FAssetData> Survivors;
    for (const FAssetData& RemainingAsset : RemainingAssets)
    {
        if (IsLeftInFolder(RemainingAsset))
        {
            Survivors.Add(RemainingAsset);
        }
    }

    TArray<FString> RemainingSubPaths;
    AssetRegistry.GetSubPaths(FolderPath, RemainingSubPaths, true);

    bool bDirectoryExistsOnDisk = false;
    FString VerifyLocalPath;
    if (FPackageName::TryConvertLongPackageNameToFilename(FolderPath, VerifyLocalPath))
    {
        bDirectoryExistsOnDisk = FPlatformFileManager::Get().GetPlatformFile().DirectoryExists(*VerifyLocalPath);
    }

    if (Survivors.Num() == 0 && RemainingSubPaths.Num() == 0 && !bDirectoryExistsOnDisk)
    {
        UE_LOG(LogMcpSafeOperations, Log,
            TEXT("McpSafeDeleteFolder: Successfully deleted '%s' (%d stale registry entries for objects pending collection)"),
            *FolderPath, RemainingAssets.Num());
        return true;
    }

    UE_LOG(LogMcpSafeOperations, Warning,
        TEXT("McpSafeDeleteFolder: Directory still exists after deletion attempt (remainingAssets=%d survivors=%d remainingSubPaths=%d existsOnDisk=%d)"),
        RemainingAssets.Num(), Survivors.Num(), RemainingSubPaths.Num(), bDirectoryExistsOnDisk ? 1 : 0);

    for (const FAssetData& Survivor : Survivors)
    {
        const FString SurvivorPath = MCP_ASSET_DATA_GET_SOFT_PATH(Survivor);
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpSafeDeleteFolder: Remaining asset: %s (%s)"),
            *SurvivorPath, *MCP_ASSET_DATA_GET_CLASS_PATH(Survivor));
        if (OutRemaining) { OutRemaining->Add(SurvivorPath); }
    }

    for (const FString& RemainingSubPath : RemainingSubPaths)
    {
        UE_LOG(LogMcpSafeOperations, Warning,
            TEXT("McpSafeDeleteFolder: Remaining subpath: %s"),
            *RemainingSubPath);
        if (OutRemaining) { OutRemaining->Add(RemainingSubPath + TEXT("/")); }
    }
    return false;
}

}

}
