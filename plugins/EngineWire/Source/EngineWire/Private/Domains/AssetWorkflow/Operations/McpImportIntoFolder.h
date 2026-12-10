#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UAssetImportTask;

// manage_asset import puts everything a file makes in the call's destination folder. Interchange's glTF pipeline asset
// (and any project pipeline that sets them) adds a folder named after the scene and one per asset type
// (<dest>/<Scene>/StaticMeshes, .../Materials): the mesh missed its destination, the occupied-destination check looked
// in the wrong place, and a second import replaced the first without overwrite. While one of these lives, the task runs
// the pipelines Interchange would have chosen for the file (the project's default stack, or its list for the file's
// translator) with those two folder switches off, and nothing else changed. A task with a factory or options of its
// own is left alone, as is an engine without the pipeline override (it imports as before).
struct FMcpImportIntoFolder
{
    explicit FMcpImportIntoFolder(UAssetImportTask& Task);

    // The source data, the override and its pipelines: the task holds only paths to them, so they are kept until the
    // import has run.
    TArray<TStrongObjectPtr<UObject>> Held;
};
