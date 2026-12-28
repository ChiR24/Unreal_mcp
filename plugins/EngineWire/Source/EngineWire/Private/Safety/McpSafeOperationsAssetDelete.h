#pragma once

#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsDeleteQuiesce.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "ObjectTools.h"
#include "UObject/Linker.h"
#include "UObject/UObjectIterator.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpSafeOperations
{


/**
 * UEditorAssetLibrary::DeleteAsset can succeed without removing the file: for
 * a Blueprint loaded from disk the objects went, the .uasset stayed, the asset
 * left the registry until the next editor start and then came back.
 * (ObjectTools::CleanupAfterSuccessfulDelete skips the file of any package it
 * still finds referenced, and leaves that package loaded.)
 * McpRemoveLeftoverPackageFile finishes such a delete the way
 * DeleteWorldPackagesByPath does: unload the package, and only once it really
 * is unloaded, remove the file. True only when the file is gone.
 */
inline bool McpRemoveLeftoverPackageFile(const FString& PackageName)
{
    FString Filename;
    if (!FPackageName::DoesPackageExist(PackageName, &Filename))
    {
        return true;
    }

    // Routine for every Blueprint loaded from disk, so at Log: a warning here rode every delete reply as if it failed.
    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpRemoveLeftoverPackageFile: '%s' was deleted in memory but its file remained; unloading the package and removing the file"),
        *PackageName);
    if (UPackage* Leftover = FindObject<UPackage>(nullptr, *PackageName))
    {
        FText UnloadError;
        UPackageTools::UnloadPackages({Leftover}, UnloadError, true);
    }
    if (FindObject<UPackage>(nullptr, *PackageName))
    {
        UE_LOG(LogMcpSafeOperations, Warning,
            TEXT("McpRemoveLeftoverPackageFile: '%s' is still loaded, so its file was kept"), *PackageName);
        return false;
    }

    // A package destroyed by GC only queues its linker, which keeps the file
    // open until the queue is flushed; delete while it is open fails on Windows.
    DeleteLoaders();
    // Not quiet: a refusal logs the OS error code.
    const bool bDeleted = IFileManager::Get().Delete(*FPaths::ConvertRelativePathToFull(Filename), false, true, false);
    ScanPathSynchronous(FPaths::GetPath(PackageName), false);
    // A file something still holds open is removed when the last handle closes, so it can show a while longer: a
    // delete the system accepted is done. A struct reported "still on disk" was gone at the next editor start.
    return bDeleted || !FPackageName::DoesPackageExist(PackageName);
}

/**
 * Runs the engine delete, then removes a file it left behind. A path-restricted caller deletes only in its prefixes,
 * and never an asset that content outside them still uses: the delete would break that content, which it may not
 * change, and is not a step its write barrier could undo. Loaded and quiesced first, never loaded and deleted in one go
 * as UEditorAssetLibrary::DeleteAsset does: the quiesce releases the loader's pins on what was just loaded
 * (McpReleaseLoaderPins).
 */
inline bool McpDeleteAssetAndFile(const FString& AssetPath)
{
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(AssetPath))
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s is outside the caller's allowed paths and was not deleted."), *AssetPath);
        return false;
    }
    const FString PackageName = FPackageName::ObjectPathToPackageName(AssetPath);
    // Checked whatever route asked for the delete, a forced one included: its referencers on disk and in memory.
    if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted() && McpUsedOutsideCaller(McpOutsideReferencers(PackageName, {PackageName})))
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s is still used by content outside the caller's allowed paths and was not deleted."), *AssetPath);
        return false;
    }
    if (!GEditor || McpHandlerUtils::IsPlaySessionRunning())
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s was not deleted while Play in Editor runs."), *AssetPath);
        return false;
    }
    // The level open in the editor stays loaded under it, so its file could never go: the editor is first moved to a
    // new blank map, as a folder delete holding the open level does (SwitchAwayFromFolderWorldsIfNeeded).
    if (const UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld(); Open && Open->GetOutermost()->GetName().Equals(PackageName, ESearchCase::IgnoreCase))
    {
        // NewMap drops every unsaved change in the open world without a prompt, its own and a sublevel's (its package, or its
        // World Partition actors' packages): with any, the delete is refused.
        if (Open->GetOutermost()->IsDirty())
        {
            UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s is the level open in the editor and has unsaved changes: save it, or open another level without saving it, first. Nothing was deleted."), *AssetPath);
            return false;
        }
        TArray<FString> Sublevels;
        for (const ULevel* Level : Open->GetLevels())
        {
            const UPackage* Package = Level ? Level->GetOutermost() : nullptr;
            if (Package && Package != Open->GetOutermost() && Package->GetName().StartsWith(TEXT("/Game/")))
            {
                Sublevels.Add(Package->GetName());
            }
        }
        for (TObjectIterator<UPackage> It; It && Sublevels.Num(); ++It)
        {
            const FString Name = It->GetName();
            const FString* Owner = It->IsDirty() ? Sublevels.FindByPredicate([&Name](const FString& Sub)
                { return Name == Sub || Name.StartsWith(TEXT("/Game/__ExternalActors__") + Sub.RightChop(5) + TEXT("/")); }) : nullptr;
            if (Owner)
            {
                UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s is the level open in the editor and its sublevel %s has unsaved changes; save it first. Nothing was deleted."),
                    *AssetPath, **Owner);
                return false;
            }
        }
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s is the level open in the editor; switching to a transient editor world first."), *AssetPath);
        if (!GEditor->NewMap(false))
        {
            UE_LOG(LogMcpSafeOperations, Error, TEXT("McpDeleteAssetAndFile: no transient editor world could be made, so the open level %s was not deleted."), *AssetPath);
            return false;
        }
        McpSafePostDeleteGC();
    }
    McpMoveUndoneAside({PackageName});
    UObject* Asset = UEditorAssetLibrary::LoadAsset(AssetPath);
    if (!Asset)
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpDeleteAssetAndFile: %s could not be loaded, so it was not deleted."), *AssetPath);
        return false;
    }
    TArray<UObject*> Batch{Asset};
    McpQuiesceBeforeBatchDelete(Batch);
    const bool bDeleted = ObjectTools::ForceDeleteObjects(Batch, false) == 1;
    McpQuiesceAfterBatchDelete(Batch);
    return bDeleted && McpRemoveLeftoverPackageFile(FPackageName::ObjectPathToPackageName(AssetPath));
}


}
