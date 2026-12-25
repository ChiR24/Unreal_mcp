#pragma once

#include "Foundation/McpCapabilityPrincipal.h"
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
// behind, actors of a level that no longer exists, which no load or delete could reach again. Only the level's own
// packages go: each sits at <mirror>/<two hash folders>/<name>, exactly three parts below the mirror, while a level
// nested under it (City/City_Interior beside City) keeps its own at four or more, and is left as it is. Folders the
// delete leaves empty go too.
inline bool DeleteLevelExternalPackages(const FString& PackagePath)
{
    if (!PackagePath.StartsWith(TEXT("/Game/")) || PackagePath.Len() <= 6)
    {
        return true;
    }
    bool bOk = true;
    const FString Relative = PackagePath.RightChop(6);
    TArray<FString> DeletedFiles;
    for (const TCHAR* Root : {TEXT("__ExternalActors__"), TEXT("__ExternalObjects__")})
    {
        FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Root / Relative);
        FPaths::NormalizeDirectoryName(Directory);
        if (!IFileManager::Get().DirectoryExists(*Directory))
        {
            continue;
        }
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*.uasset"), true, false);
        for (const FString& File : Files)
        {
            TArray<FString> Parts;
            File.RightChop(Directory.Len() + 1).ParseIntoArray(Parts, TEXT("/"));
            if (Parts.Num() != 3)
            {
                continue;  // another level's, nested under this one
            }
            if (IFileManager::Get().Delete(*File, false, true, true))
            {
                DeletedFiles.Add(File);
            }
            else
            {
                bOk = false;
                UE_LOG(LogMcpSafeOperations, Warning, TEXT("DeleteLevelExternalPackages: Failed to delete %s"), *File);
            }
        }
        TArray<FString> Dirs;
        IFileManager::Get().FindFilesRecursive(Dirs, *Directory, TEXT("*"), false, true);
        Dirs.Add(Directory);
        Dirs.Sort([](const FString& L, const FString& R) { return L.Len() > R.Len(); });
        for (const FString& Dir : Dirs)
        {
            TArray<FString> Left;
            IFileManager::Get().FindFilesRecursive(Left, *Dir, TEXT("*"), true, false);
            if (Left.Num() == 0)
            {
                IFileManager::Get().DeleteDirectory(*Dir, false, false);
            }
        }
    }
    if (DeletedFiles.Num() > 0)
    {
        FAssetRegistryModule::GetRegistry().ScanModifiedAssetFiles(DeletedFiles);
    }
    return bOk;
}

// The external packages under Folder (a long package path in any content mount) whose level is gone: an external actor
// or object package sits at <mount>/<root>/<level path>/<two hash folders>/<name>, so its level is its path less the
// last three parts. Each one whose level package exists nowhere (DoesPackageExist, wherever the mount maps it) is
// deleted, when the caller may write it, after it is unloaded if loaded; then the folders that leaves empty. Returns
// how many went.
inline int32 DeleteOrphanExternalPackages(const FString& Folder)
{
    const int32 MountEnd = Folder.Len() > 1 ? Folder.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1) : INDEX_NONE;
    const FString Mount = MountEnd == INDEX_NONE ? Folder + TEXT("/") : Folder.Left(MountEnd + 1); // "/Game/"
    const FString Relative = MountEnd == INDEX_NONE ? FString() : Folder.Mid(MountEnd);          // "" or "/Sub/Folder"
    FString ContentFile;
    if (Mount == TEXT("/Engine/") || Mount == TEXT("/Script/") || !FPackageName::TryConvertLongPackageNameToFilename(Mount, ContentFile))
    {
        return 0;
    }
    const FString Content = FPaths::ConvertRelativePathToFull(ContentFile);
    TArray<FString> DeletedFiles;
    for (const TCHAR* Root : {TEXT("__ExternalActors__"), TEXT("__ExternalObjects__")})
    {
        const FString RootDir = Content / Root;
        const FString Scan = RootDir + Relative;
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Scan, TEXT("*.uasset"), true, false);
        for (const FString& File : Files)
        {
            TArray<FString> Parts;
            File.RightChop(RootDir.Len() + 1).ParseIntoArray(Parts, TEXT("/"));
            if (Parts.Num() < 4)
            {
                continue;
            }
            const FString PackageName = Mount + Root + TEXT("/") + FPaths::GetBaseFilename(File.RightChop(RootDir.Len() + 1), false);
            Parts.SetNum(Parts.Num() - 3);
            const FString Level = Mount + FString::Join(Parts, TEXT("/"));
            if (FPackageName::DoesPackageExist(Level) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName))
            {
                continue;
            }
            if (UPackage* Loaded = FindPackage(nullptr, *PackageName))
            {
                FText UnloadError;
                if (!UPackageTools::UnloadPackages({Loaded}, UnloadError, true))
                {
                    UE_LOG(LogMcpSafeOperations, Warning, TEXT("DeleteOrphanExternalPackages: %s stays (would not unload: %s)"), *PackageName, *UnloadError.ToString());
                    continue;
                }
            }
            if (IFileManager::Get().Delete(*File, false, true, true))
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
                IFileManager::Get().DeleteDirectory(*Dir, false, false);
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
                continue;
            }
        }
        else
        {
            UE_LOG(LogMcpSafeOperations, Log,
                TEXT("DeleteWorldPackagesByPath: Map file does not exist: %s"),
                *AbsoluteMapFilename);
            continue;
        }

        bool bComplete = true;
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
                    bComplete = false;
                }
            }
        }

        if (bDeletedMap)
        {
            bComplete &= DeleteLevelExternalPackages(PackagePath);
        }

        // The registry keeps a deleted file until it is told the file changed; a path scan skips a
        // path it has already seen, so every deleted map used to count as still present.
        AssetRegistry.ScanModifiedAssetFiles({AbsoluteMapFilename});

        TArray<FAssetData> RemainingWorldAssets;
        AssetRegistry.GetAssetsByPackageName(AssetData.PackageName, RemainingWorldAssets, true);
        const bool bRegistryPackageGone = RemainingWorldAssets.Num() == 0;

        if (bComplete && bDeletedMap && !FileManager.FileExists(*AbsoluteMapFilename) && bRegistryPackageGone)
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
