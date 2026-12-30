#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/BridgeHelpers/Assets/McpTextureBuilds.h"
#include "Foundation/Diagnostics/McpSlowPhase.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpOwnTransaction.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Safety/McpSafeOperationsLog.h"
#include "Safety/McpMissingReferences.h"
#include "PackageTools.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentStreaming.h"
#include "CoreGlobals.h"
#include "Engine/Texture.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Materials/MaterialInterface.h"
#include "RenderingThread.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectHash.h"

namespace McpSafeOperations
{
// A package nobody keeps as work: none, transient, or under /Temp/, /Transient/ or /Engine/Transient. Saves skip it
// and a level load does not count it as unsaved.
inline bool McpIsScratchPackage(const UPackage* Package)
{
    if (!Package || Package->HasAnyFlags(RF_Transient))
    {
        return true;
    }
    const FString PackagePath = Package->GetPathName();
    return PackagePath.StartsWith(TEXT("/Temp/")) || PackagePath.StartsWith(TEXT("/Transient/")) ||
           PackagePath.StartsWith(TEXT("/Engine/Transient"));
}

// The dirty packages that block a level load, each once and none of them scratch: world packages first, OutWorldCount
// of them. Engine content is no blocking content package: McpSafeAssetSave never saves it, so saveDirtyPackages could
// not clear it, and a Niagara sprite renderer dirties /Engine/BasicShapes/BasicShapeMaterial by setting a usage flag.
// One such flag refused every later level change for the rest of the editor session.
inline TArray<UPackage*> McpBlockingDirtyPackages(int32& OutWorldCount)
{
    TArray<UPackage*> WorldPackages;
    TArray<UPackage*> ContentPackages;
    FEditorFileUtils::GetDirtyWorldPackages(WorldPackages);
    FEditorFileUtils::GetDirtyContentPackages(ContentPackages);
    TArray<UPackage*> Blocking;
    for (UPackage* Package : WorldPackages)
    {
        if (!McpIsScratchPackage(Package))
        {
            Blocking.AddUnique(Package);
        }
    }
    OutWorldCount = Blocking.Num();
    for (UPackage* Package : ContentPackages)
    {
        if (!McpIsScratchPackage(Package) && !IsEngineContentPackage(Package->GetName()))
        {
            Blocking.AddUnique(Package);
        }
    }
    return Blocking;
}

// Whether the running request's caller is told of a dirty package: a caller held to path prefixes only of one inside
// them (an actor's own file by its level's map), so no list or count of unsaved work says anything of another team's.
inline bool McpToldOfDirtyPackage(const UPackage* Package)
{
    return McpCapabilityPrincipal::ActiveRequestPermitsPath(McpReplyJudge::AnswersTo(Package->GetName()));
}

// McpBlockingDirtyPackages as the running request's caller is told of them, world packages first, OutWorldCount of them.
inline TArray<UPackage*> McpToldBlockingDirtyPackages(int32& OutWorldCount)
{
    int32 WorldCount = 0;
    const TArray<UPackage*> Blocking = McpBlockingDirtyPackages(WorldCount);
    TArray<UPackage*> Told;
    OutWorldCount = 0;
    for (int32 Index = 0; Index < Blocking.Num(); ++Index)
    {
        if (McpToldOfDirtyPackage(Blocking[Index]))
        {
            Told.Add(Blocking[Index]);
            OutWorldCount += Index < WorldCount ? 1 : 0;
        }
    }
    return Told;
}

// How many of McpToldBlockingDirtyPackages are world packages and how many content packages.
inline void McpCountBlockingDirtyPackages(int32& OutWorldPackages, int32& OutContentPackages)
{
    OutContentPackages = McpToldBlockingDirtyPackages(OutWorldPackages).Num() - OutWorldPackages;
}

// An editor with no one to answer a save prompt: unattended, a commandlet, or no renderer (-nullrhi). A level load
// there refuses over dirty packages instead of asking.
inline bool McpIsHeadlessEditor()
{
    return FApp::IsUnattended() || IsRunningCommandlet() || FParse::Param(FCommandLine::Get(), TEXT("nullrhi"));
}

// Refreshes the Asset Registry for one package or folder path right away.
inline void ScanPathSynchronous(const FString& InPath, bool bRecursive = true)
{
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().ScanPathsSynchronous({InPath}, bRecursive);
}

// Whether PackageName has a .uasset or .umap file on disk.
inline bool McpPackageHasBackingFile(const FString& PackageName)
{
    FString Filename;
    for (const FString& Extension : {FPackageName::GetAssetPackageExtension(), FPackageName::GetMapPackageExtension()})
    {
        if (FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, Extension) &&
            IFileManager::Get().FileExists(*FPaths::ConvertRelativePathToFull(Filename)))
        {
            return true;
        }
    }
    return false;
}

// Whether Asset is an actor deleted in the editor whose file is gone: AActor::IsAsset keeps a dead external actor an
// asset (so save dialogs show it deleted), and the asset registry lists it from memory while anything holds it, such
// as the undo history of its open map, after the map's save removed its file.
inline bool McpIsDeletedInMemory(const FAssetData& Asset)
{
    const FString ObjectPath = MCP_ASSET_DATA_GET_SOFT_PATH(Asset);
    const UObject* Object = ObjectPath.IsEmpty() ? nullptr : FindObject<UObject>(nullptr, *ObjectPath);
    return Object && !IsValid(Object) && !McpPackageHasBackingFile(Asset.PackageName.ToString());
}

// Announces Asset to the Asset Registry as made, only while its package has no file on disk. AssetCreated broadcasts
// the registry's asset-added event and flags the package newly created, so a save helper that called it every time told
// a restore point (its created list and cleanup call), the change journal and the Content Browser that an asset saved
// again had just been made.
inline void McpAnnounceIfNew(UObject* Asset)
{
    if (Asset && !McpPackageHasBackingFile(Asset->GetOutermost()->GetName()))
    {
        FAssetRegistryModule::AssetCreated(Asset);
    }
}

// The texture assets Package holds.
inline TArray<const UTexture*> McpTexturesOf(const UPackage* Package)
{
    TArray<const UTexture*> Textures;
    ForEachObjectWithPackage(Package, [&Textures](UObject* Object) -> bool
    {
        if (const UTexture* Texture = Cast<UTexture>(Object))
        {
            Textures.Add(Texture);
        }
        return true;
    }, MCP_GET_OBJECTS_NO_NESTED);
    return Textures;
}

// What the engine's save of a texture needs done first: its build, and its streaming.
// From UE 5.8 on the save cancels a build no worker has begun (UTexture::PreSave), and nothing begins it again: on a
// busy machine a picture just imported or edited kept its stand-in, and got no thumbnail, until it was touched again.
// Saving a texture draws its thumbnail, and the thumbnail waits for the texture to stream. That wait applies the
// removals the texture streamer has queued (a level change or a garbage collection queues them) partway through the
// streamer's update, which runs over several frames; the update's last frame then reads its list of loading textures
// by their old places. On UE 5.8.3 a texture saved right after create_level stopped the editor with "Array index out
// of bounds: 47 into an array of size 47" in FRenderAssetStreamingManager::UpdateResourceStreaming. A full update
// applies the queued removals first and leaves the streamer at the start of its next update, where the wait is safe.
inline void McpSettleTexturesBeforeSave(const UPackage* Package)
{
    const TArray<const UTexture*> Textures = Package ? McpTexturesOf(Package) : TArray<const UTexture*>();
    McpFinishTextureBuilds(Textures);
    if (Textures.Num() == 0 || IStreamingManager::HasShutdown())
    {
        return;
    }
    FStreamingManagerCollection& Streaming = IStreamingManager::Get();
    if (Streaming.IsStreamingEnabled() && Streaming.IsTextureStreamingEnabled())
    {
        Streaming.GetRenderAssetStreamingManager().UpdateResourceStreaming(0.0f, true);
    }
}

inline bool McpSafeAssetSave(UObject* Asset)
{
    if (!Asset)
    {
        return false;
    }
    // A step handed over for the request ends before the save, and the next begins after it (FMcpOwnTransaction).
    const FMcpOwnTransaction::FPause StepPause;

    UObject* AssetToSave = Asset;
    UPackage* Package = Cast<UPackage>(Asset);
    if (Package)
    {
        AssetToSave = nullptr;
        ForEachObjectWithPackage(Package, [&AssetToSave](UObject* Object) -> bool
        {
            if (Object && !Object->IsA<UPackage>() && Object->HasAnyFlags(RF_Public | RF_Standalone))
            {
                AssetToSave = Object;
                return false;
            }
            return true;
        }, MCP_GET_OBJECTS_NO_NESTED);
    }
    else
    {
        Package = Asset->GetOutermost();
    }
    if (!Package)
    {
        return false;
    }

    const FString PackageName = Package->GetName();
    if (PackageName.StartsWith(TEXT("/Temp/")) ||
        PackageName.StartsWith(TEXT("/Transient/")) ||
        Package->HasAnyFlags(RF_Transient))
    {
        return false;
    }
    // Engine content is shared by every project on this engine install: a handler that edited a /Engine asset
    // and saved it (LOD rebuilds, texture edits, reference poses) rewrote it for all of them. Only refusing
    // /Engine/Transient left every other engine package writable.
    if (IsEngineContentPackage(PackageName))
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpSafeAssetSave: %s is engine content and was not saved; edit a copy under /Game instead."), *PackageName);
        return false;
    }
    // A path-restricted caller persists only inside its prefixes. The gate checks the paths a request names; this
    // holds what else the handler reached (a default folder, an actor's asset, a dependent package) to the same rule.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName))
    {
        UE_LOG(LogMcpSafeOperations, Warning, TEXT("McpSafeAssetSave: %s is outside the caller's allowed paths and was not saved."), *PackageName);
        return false;
    }

    const FMcpSlowPhase Timed(TEXT("saving ") + PackageName, 0.2);
    Package->SetDirtyFlag(true);
    if (AssetToSave && AssetToSave != Package)
    {
        AssetToSave->MarkPackageDirty();
        McpAnnounceIfNew(AssetToSave);
    }

    // Nobody can answer a modal during an MCP call. A save that failed opened the
    // editor's message or checkout dialog and blocked the game thread until the
    // process was killed (seen in a build_graph batch).
    // Unattended, PromptForCheckoutAndSave saves directly and a dialog only logs.
    TGuardValue<bool> UnattendedSave(GIsRunningUnattendedScript, true);
    McpSettleTexturesBeforeSave(Package);
    McpHandlerUtils::NoteMeshSource(AssetToSave); // the build this save waits for leaves a mesh's source loaded
    if (AssetToSave && AssetToSave != Package)
    {
        TArray<UObject*> ObjectsToSave;
        ObjectsToSave.Add(AssetToSave);

        FlushRenderingCommands();

        const bool bSaved = UPackageTools::SavePackagesForObjects(ObjectsToSave);
        if (bSaved && McpPackageHasBackingFile(PackageName))
        {
            ScanPathSynchronous(FPaths::GetPath(PackageName), false);
            // A reference saved into a path nothing answers to, or into a package never saved, resolves to nothing
            // once the editor restarts: the saving call says so in its warnings.
            McpWarnMissingReferences(AssetToSave, EMcpMissingReferenceCheck::Save);
            return true;
        }

        if (bSaved)
        {
            UE_LOG(LogMcpSafeOperations, Warning,
                TEXT("McpSafeAssetSave: SavePackagesForObjects reported success but no package file exists for %s; trying package save fallback"),
                *PackageName);
        }
    }

    TArray<UPackage*> PackagesToSave;
    PackagesToSave.Add(Package);
    const FEditorFileUtils::EPromptReturnCode PromptSaveResult =
        FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, false, false);
    const bool bPromptSaveSucceeded =
        PromptSaveResult == FEditorFileUtils::PR_Success;
    const bool bEditorSaveSucceeded =
        !bPromptSaveSucceeded && UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, false);
    const bool bExistsOnDisk = McpPackageHasBackingFile(PackageName);

    if ((bPromptSaveSucceeded || bEditorSaveSucceeded) && bExistsOnDisk)
    {
        ScanPathSynchronous(FPaths::GetPath(PackageName), false);
        McpWarnMissingReferences(Package, EMcpMissingReferenceCheck::Save);
        return true;
    }

    return false;
}


}
