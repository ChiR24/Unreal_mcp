#pragma once

#include "Safety/McpDeletedInputMappings.h"
#include "Safety/McpSafeOperationsDeleteCompilation.h"
#include "Misc/PackageName.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace McpSafeOperations
{

// An asset whose making was undone counts as garbage and is found by its path all the same. A collection takes it from whatever holds it,
// so the delete that had looked it up read freed memory and the editor closed; while the undo history holds it, no collection takes it and
// its file cannot be loaded beside it. Its package steps aside, as in the engine's own reload, and the file is an asset like any other.
inline void McpMoveUndoneAside(const TArray<FString>& PackageNames)
{
    for (const FString& Name : PackageNames)
    {
        UPackage* const Package = FindPackage(nullptr, *Name);
        const UObject* const Asset = Package ? FindObjectFast<UObject>(Package, FPackageName::GetShortFName(Name)) : nullptr;
        if (Asset && !IsValid(Asset))
        {
            ForEachObjectWithPackage(Package, [](UObject* Each) { Each->ClearFlags(RF_Standalone); return true; }); // it goes once the history lets go
            Package->ClearDirtyFlag();
            Package->Rename(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/McpUndone")).ToString(), nullptr,
                            REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
        }
    }
}

inline void McpQuiesceBeforeBatchDelete(TArray<UObject*>& BatchObjects)
{
    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpQuiesceBeforeBatchDelete: Starting pre-delete quiesce for %d objects"),
        BatchObjects.Num());

    UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (AssetEditorSubsystem)
    {
        for (UObject* Asset : BatchObjects)
        {
            if (Asset)
            {
                AssetEditorSubsystem->CloseAllEditorsForAsset(Asset);
            }
        }
    }

    McpFinishCompilationForBatch(BatchObjects, TEXT("pre-delete"));
    McpRemoveMappingsOfDeleted(BatchObjects);
    {
        // The batch is held through the collections: a plain list keeps nothing alive, so an object of it without
        // RF_Standalone would be collected and the delete would read a freed pointer. What counts as garbage goes even so,
        // and the holding list alone knows of it.
        const TGCObjectsScopeGuard<UObject> HoldBatch(BatchObjects);
        McpSettleAndCollectGarbage();
        McpReleaseLoaderPins();
        BatchObjects = HoldBatch.Get();
        BatchObjects.Remove(nullptr);
    }

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpQuiesceBeforeBatchDelete: Pre-delete quiesce complete"));
}

inline void McpQuiesceAfterBatchDelete(const TArray<UObject*>& BatchObjects)
{
    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpQuiesceAfterBatchDelete: Starting post-delete quiesce for %d objects"),
        BatchObjects.Num());

    McpSettleMappingsOfDeleted();  // the mappings of an action the delete left go back
    McpSettleAndCollectGarbage();

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpQuiesceAfterBatchDelete: Post-delete quiesce complete"));
}

inline void McpQuiesceAnimBlueprintBeforeDelete(UAnimBlueprint* AnimBlueprint)
{
    if (!AnimBlueprint)
    {
        return;
    }

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpQuiesceAnimBlueprintBeforeDelete: Starting AnimBlueprint-specific quiesce for '%s'"),
        *AnimBlueprint->GetName());

    UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (AssetEditorSubsystem)
    {
        AssetEditorSubsystem->CloseAllEditorsForAsset(AnimBlueprint);

        UE_LOG(LogMcpSafeOperations, Log,
            TEXT("McpQuiesceAnimBlueprintBeforeDelete: Closed all editors for '%s'"),
            *AnimBlueprint->GetName());
    }

    if (GEditor)
    {
        USelection* SelectedObjects = GEditor->GetSelectedObjects();
        if (SelectedObjects && SelectedObjects->IsSelected(AnimBlueprint))
        {
            SelectedObjects->Deselect(AnimBlueprint);
            UE_LOG(LogMcpSafeOperations, Log,
                TEXT("McpQuiesceAnimBlueprintBeforeDelete: Deselected AnimBlueprint '%s'"),
                *AnimBlueprint->GetName());
        }

        // The selection lets go of what the delete removes, as far as this caller reaches: for a caller held to paths,
        // another team's selected actors and the BSP surfaces of its levels stay as they are.
        McpHandlerUtils::DeselectReachableActors(false, true, false);
    }

    FlushRenderingCommands();
    FPlatformProcess::Sleep(0.050f);
    FlushRenderingCommands();

    UE_LOG(LogMcpSafeOperations, Log,
        TEXT("McpQuiesceAnimBlueprintBeforeDelete: AnimBlueprint-specific quiesce complete for '%s'"),
        *AnimBlueprint->GetName());
}


}
