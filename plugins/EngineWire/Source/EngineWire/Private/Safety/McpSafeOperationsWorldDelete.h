#pragma once

#include "Safety/McpSafeOperationsDeleteCompilation.h"

namespace McpSafeOperations
{


inline bool HasLoadedWorlds(const TArray<FAssetData>& WorldAssets)
{
    for (const FAssetData& AssetData : WorldAssets)
    {
        FString PackageName = AssetData.PackageName.ToString();
        if (FindObject<UPackage>(nullptr, *PackageName))
        {
            return true;
        }
    }
    return false;
}

// A World Partition level keeps its actors and objects in packages of their own, under the content folder's
// __ExternalActors__ and __ExternalObjects__ mirrors of its path: a level deleted without them left those packages
// behind, actors of a level that no longer exists, which no load or delete could reach again.
inline void DeleteLevelExternalPackages(const FString& PackagePath)
{
    if (!PackagePath.StartsWith(TEXT("/Game/")))
    {
        return;
    }
    const FString Relative = PackagePath.RightChop(6);
    for (const TCHAR* Root : {TEXT("__ExternalActors__"), TEXT("__ExternalObjects__")})
    {
        FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Root / Relative);
        FPaths::NormalizeDirectoryName(Directory);
        if (!Relative.IsEmpty() && IFileManager::Get().DirectoryExists(*Directory) &&
            !IFileManager::Get().DeleteDirectory(*Directory, false, true))
        {
            UE_LOG(LogMcpSafeOperations, Warning, TEXT("DeleteWorldPackagesByPath: Failed to delete %s"), *Directory);
        }
    }
}

// The external packages under Folder (a /Game path) whose level is gone: an external actor or object package sits at
// <root>/<level path>/<two hash folders>/<name>, so its level is its path less the last three parts. Each one whose level
// has no map file is deleted, with the folders that leaves empty; returns how many.
inline int32 DeleteOrphanExternalPackages(const FString& Folder)
{
    if (Folder != TEXT("/Game") && !Folder.StartsWith(TEXT("/Game/")))
    {
        return 0;
    }
    const FString Relative = Folder.RightChop(5); // "" or "/Sub/Folder"
    const FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
    TArray<FString> DeletedFiles;
    for (const TCHAR* Root : {TEXT("__ExternalActors__"), TEXT("__ExternalObjects__")})
    {
        const FString RootDir = Content / Root;
        const FString Scan = RootDir + Relative;
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Scan, TEXT("*.uasset"), true, false);
        for (const FString& File : Files)
        {
            FString InRoot = File.RightChop(RootDir.Len() + 1);
            TArray<FString> Parts;
            InRoot.ParseIntoArray(Parts, TEXT("/"));
            if (Parts.Num() < 4)
            {
                continue;
            }
            Parts.SetNum(Parts.Num() - 3);
            const FString Map = Content / FString::Join(Parts, TEXT("/")) + FPackageName::GetMapPackageExtension();
            if (!IFileManager::Get().FileExists(*Map) && IFileManager::Get().Delete(*File, false, true, true))
            {
                DeletedFiles.Add(File);
            }
        }
        // Folders left empty, deepest first.
        TArray<FString> Dirs;
        IFileManager::Get().FindFilesRecursive(Dirs, *Scan, TEXT("*"), false, true);
        Dirs.Sort([](const FString& L, const FString& R) { return L.Len() > R.Len(); });
        for (const FString& Dir : Dirs)
        {
            TArray<FString> Left;
            IFileManager::Get().FindFilesRecursive(Left, *Dir, TEXT("*"), true, false);
            if (Left.Num() == 0)
            {
                IFileManager::Get().DeleteDirectory(*Dir, false, true);
            }
        }
    }
    if (DeletedFiles.Num() > 0)
    {
        FAssetRegistryModule::GetRegistry().ScanModifiedAssetFiles(DeletedFiles);
    }
    return DeletedFiles.Num();
}

inline int32 DeleteWorldPackagesByPath(const TArray<FAssetData>& WorldAssets)
{
    int32 DeletedCount = 0;
    IFileManager& FileManager = IFileManager::Get();
    FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
    IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

    if (!UnloadLoadedPackagesForAssets(WorldAssets, TEXT("DeleteWorldPackagesByPath")))
    {
        UE_LOG(LogMcpSafeOperations, Error,
            TEXT("DeleteWorldPackagesByPath: Failed to unload one or more loaded world packages before file deletion"));
        return INDEX_NONE;
    }

    for (const FAssetData& AssetData : WorldAssets)
    {
        const FString PackagePath = AssetData.PackageName.ToString();

        FString MapFilename;
        if (!FPackageName::TryConvertLongPackageNameToFilename(PackagePath, MapFilename, FPackageName::GetMapPackageExtension()))
        {
            UE_LOG(LogMcpSafeOperations, Warning,
                TEXT("DeleteWorldPackagesByPath: Could not convert map package to filename: %s"),
                *PackagePath);
            continue;
        }

        FString AbsoluteMapFilename = FPaths::ConvertRelativePathToFull(MapFilename);
        FPaths::NormalizeFilename(AbsoluteMapFilename);

        bool bDeletedMap = false;
        if (FileManager.FileExists(*AbsoluteMapFilename))
        {
            UE_LOG(LogMcpSafeOperations, Log,
                TEXT("DeleteWorldPackagesByPath: Deleting map file: %s"),
                *AbsoluteMapFilename);
            bDeletedMap = FileManager.Delete(*AbsoluteMapFilename, false, true, true);
            if (!bDeletedMap)
            {
                UE_LOG(LogMcpSafeOperations, Warning,
                    TEXT("DeleteWorldPackagesByPath: Failed to delete map file: %s"),
                    *AbsoluteMapFilename);
            }
        }
        else
        {
            UE_LOG(LogMcpSafeOperations, Log,
                TEXT("DeleteWorldPackagesByPath: Map file does not exist: %s"),
                *AbsoluteMapFilename);
        }

        const FString BuiltDataPackagePath = PackagePath + TEXT("_BuiltData");
        FString BuiltDataFilename;
        if (FPackageName::TryConvertLongPackageNameToFilename(BuiltDataPackagePath, BuiltDataFilename, FPackageName::GetAssetPackageExtension()))
        {
            FString AbsoluteBuiltDataFilename = FPaths::ConvertRelativePathToFull(BuiltDataFilename);
            FPaths::NormalizeFilename(AbsoluteBuiltDataFilename);
            if (FileManager.FileExists(*AbsoluteBuiltDataFilename))
            {
                UE_LOG(LogMcpSafeOperations, Log,
                    TEXT("DeleteWorldPackagesByPath: Deleting built data file: %s"),
                    *AbsoluteBuiltDataFilename);
                if (!FileManager.Delete(*AbsoluteBuiltDataFilename, false, true, true))
                {
                    UE_LOG(LogMcpSafeOperations, Warning,
                        TEXT("DeleteWorldPackagesByPath: Failed to delete built data file: %s"),
                        *AbsoluteBuiltDataFilename);
                }
            }
        }

        if (bDeletedMap)
        {
            DeleteLevelExternalPackages(PackagePath);
        }

        // The registry keeps a deleted file until it is told the file changed; a path scan skips a
        // path it has already seen, so every deleted map used to count as still present.
        AssetRegistry.ScanModifiedAssetFiles({AbsoluteMapFilename});

        TArray<FAssetData> RemainingWorldAssets;
        AssetRegistry.GetAssetsByPackageName(AssetData.PackageName, RemainingWorldAssets, true);
        const bool bRegistryPackageGone = RemainingWorldAssets.Num() == 0;

        if (bDeletedMap && !FileManager.FileExists(*AbsoluteMapFilename) && bRegistryPackageGone)
        {
            ++DeletedCount;
        }
        else
        {
            UE_LOG(LogMcpSafeOperations, Warning,
                TEXT("DeleteWorldPackagesByPath: World package still present after delete attempt (package=%s deletedMap=%d fileExists=%d registryCount=%d)"),
                *PackagePath,
                bDeletedMap ? 1 : 0,
                FileManager.FileExists(*AbsoluteMapFilename) ? 1 : 0,
                RemainingWorldAssets.Num());
        }
    }

    McpSafePostDeleteGC();

    return DeletedCount;
}


}
