#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Safety/McpSafeOperationsLog.h"
#include "PackageTools.h"

#include "Animation/AnimBlueprint.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "BlueprintActionDatabase.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Selection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace McpSafeOperations
{


inline void McpPreClearBlueprintActionDatabase(UObject* Asset)
{
    if (!Asset)
    {
        return;
    }

    if (!Asset->IsA<UBlueprint>())
    {
        return;
    }

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpPreClearBlueprintActionDatabase: Pre-clearing action database for '%s'"),
        *Asset->GetName());

    if (FBlueprintActionDatabase* ActionDB = FBlueprintActionDatabase::TryGet())
    {
        ActionDB->ClearAssetActions(Asset);
    }
    else
    {
        UE_LOG(LogMcpSafeOperations, Verbose,
            TEXT("McpPreClearBlueprintActionDatabase: Action database not initialized for '%s'"),
            *Asset->GetName());
    }

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpPreClearBlueprintActionDatabase: Pre-clear complete for '%s'"),
        *Asset->GetName());
}

inline void McpSafePostDeleteGC()
{
    FlushRenderingCommands();

    if (GEditor)
    {
        GEditor->ForceGarbageCollection(true);
    }

    FlushRenderingCommands();
}

// The settle step of every quiesce here: flush rendering, wait one 60 Hz frame, collect garbage.
inline void McpSettleAndCollectGarbage()
{
    FlushRenderingCommands();
    FPlatformProcess::Sleep(0.016f);
    McpSafePostDeleteGC();
}

/**
 * Run before any engine delete (ObjectTools::ForceDeleteObjects or DeleteObjects) of assets that may have just been
 * loaded. Until its cleanup queue is flushed, the package loader pins the public exports of a package it loaded
 * (EInternalObjectFlags::LoaderImport, a garbage collection keep flag). ObjectTools' reference check counts such a
 * pinned subobject as "referenced internally", its IsReferenced pass leaves the asset's own subobjects out and finds
 * it free, and on that disagreement the engine turns Editor.UseLegacyGetReferencersForDeletion on for the rest of
 * the session: every later delete serializes every object in memory once per level of referencers, and deleting a
 * folder of generated Blueprints took minutes. Collection flushes that queue as it starts, so collect now (the
 * settle step only asks for a collection next frame).
 */
inline void McpReleaseLoaderPins()
{
    FlushAsyncLoading();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
}

inline void McpQuiesceAllState()
{
    UE_LOG(LogMcpSafeOperations, Log, TEXT("McpQuiesceAllState: Starting full editor quiesce"));

    FAssetCompilingManager& CompilingManager = FAssetCompilingManager::Get();
    int32 RemainingAssets = CompilingManager.GetNumRemainingAssets();
    if (RemainingAssets > 0)
    {
        UE_LOG(LogMcpSafeOperations, Log,
            TEXT("McpQuiesceAllState: Waiting for %d compiling assets"), RemainingAssets);
        CompilingManager.FinishAllCompilation();
    }

    McpSettleAndCollectGarbage();

    UE_LOG(LogMcpSafeOperations, Log, TEXT("McpQuiesceAllState: Editor quiesce completed"));
}

inline void McpFinishCompilationForBatch(TArray<UObject*>& BatchObjects, const TCHAR* Context)
{
    FAssetCompilingManager& CompilingManager = FAssetCompilingManager::Get();

    int32 GlobalRemaining = CompilingManager.GetNumRemainingAssets();
    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpFinishCompilationForBatch: [%s] %d global compiling assets, %d objects in batch"),
        Context, GlobalRemaining, BatchObjects.Num());

    if (BatchObjects.Num() > 0)
    {
        MCP_FINISH_COMPILATION_FOR_OBJECTS(CompilingManager, BatchObjects);
    }

    GlobalRemaining = CompilingManager.GetNumRemainingAssets();
    if (GlobalRemaining > 0)
    {
        UE_LOG(LogMcpSafeOperations, Log,
            TEXT("McpFinishCompilationForBatch: [%s] Finishing remaining %d global assets"),
            Context, GlobalRemaining);
        CompilingManager.FinishAllCompilation();
    }

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpFinishCompilationForBatch: [%s] Compilation barriers complete"), Context);
}

inline bool UnloadLoadedPackagesForAssets(const TArray<FAssetData>& Assets, const TCHAR* LogContext)
{
    TArray<UPackage*> PackagesToUnload;
    TArray<UObject*> LoadedObjectsForCompilation;
    TSet<FName> SeenPackages;

    for (const FAssetData& AssetData : Assets)
    {
        const FString PackagePath = AssetData.PackageName.ToString();
        if (UPackage* Package = FindObject<UPackage>(nullptr, *PackagePath))
        {
            if (!SeenPackages.Contains(Package->GetFName()))
            {
                SeenPackages.Add(Package->GetFName());
                PackagesToUnload.Add(Package);
                UE_LOG(LogMcpSafeOperations, Log,
                    TEXT("%s: Loaded package scheduled for unload: %s"),
                    LogContext,
                    *PackagePath);
            }
        }

        const FString ObjectPath = MCP_ASSET_DATA_GET_SOFT_PATH(AssetData);
        if (!ObjectPath.IsEmpty())
        {
            if (UObject* ExistingObject = FindObject<UObject>(nullptr, *ObjectPath))
            {
                LoadedObjectsForCompilation.Add(ExistingObject);
            }
        }
    }

    if (PackagesToUnload.Num() == 0)
    {
        return true;
    }

    if (LoadedObjectsForCompilation.Num() > 0)
    {
        McpFinishCompilationForBatch(LoadedObjectsForCompilation, LogContext);
    }

    FlushRenderingCommands();
    if (GEditor)
    {
        GEditor->ClearPreviewComponents();
        // The selection lets go of what the delete removes, as far as this caller reaches: for a caller held to paths,
        // another team's selected actors and the BSP surfaces of its levels stay as they are.
        McpHandlerUtils::DeselectReachableActors(false, true, false);
    }

    bool bAllUnloaded = true;

    for (UPackage* PackageToUnload : PackagesToUnload)
    {
        if (!PackageToUnload)
        {
            continue;
        }

        TArray<UPackage*> SinglePackage;
        SinglePackage.Add(PackageToUnload);
        TWeakObjectPtr<UPackage> WeakPackage = PackageToUnload;

        UE_LOG(LogMcpSafeOperations, Log,
            TEXT("%s: Unloading package individually: %s"),
            LogContext,
            *PackageToUnload->GetName());

        FText ErrorMessage;
        const bool bUnloadResult = UPackageTools::UnloadPackages(SinglePackage, ErrorMessage, true);
        if (!ErrorMessage.IsEmpty())
        {
            UE_LOG(LogMcpSafeOperations, Warning,
                TEXT("%s: UnloadPackages reported for %s: %s"),
                LogContext,
                *PackageToUnload->GetName(),
                *ErrorMessage.ToString());
        }

        FlushRenderingCommands();

        if (!bUnloadResult || WeakPackage.IsValid())
        {
            bAllUnloaded = false;
            UE_LOG(LogMcpSafeOperations, Warning,
                TEXT("%s: Package still loaded after individual unload attempt: %s"),
                LogContext,
                *PackageToUnload->GetName());
        }
    }

    FlushRenderingCommands();
    return bAllUnloaded;
}


}
