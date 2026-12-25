#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"
#include "UObject/StrongObjectPtr.h"

class UAssetImportTask;

// manage_asset import puts everything a file makes in the call's destination folder. Interchange's glTF pipeline asset
// (and any project pipeline that sets them) adds a folder named after the scene and one per asset type
// (<dest>/<Scene>/StaticMeshes, .../Materials): the mesh missed its destination, the occupied-destination check looked
// in the wrong place, and a second import replaced the first without overwrite. While one of these lives, the task runs
// the pipelines Interchange would have chosen for the file (the project's default stack, or its list for the file's
// translator) with those two folder switches off, and nothing else changed, then UMcpImportNamesPipeline, which gives
// an asset of the file whose place in that one folder is taken a free name instead of writing over what is there, has
// a mesh written over with overwrite take the file's normals, and gives every mesh the call's nanite. A task
// with a factory or options of its own is left alone, as is an engine without the pipeline override (it imports as
// before; Task.bReplaceExisting alone keeps what stands at a place).
struct FMcpImportIntoFolder
{
    explicit FMcpImportIntoFolder(UAssetImportTask& Task, int32 Nanite = INDEX_NONE);

    // Each asset of the file whose place was taken, once the import has run.
    TArray<FMcpImportClash> Clashes() const;

    // The source data, the override and its pipelines: the task holds only paths to them, so they are kept until the
    // import has run.
    TArray<TStrongObjectPtr<UObject>> Held;

private:
    TWeakObjectPtr<UMcpImportClashes> Found;
};
