#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"
#include "Domains/AssetWorkflow/Import/McpImportRig.h"
#include "UObject/StrongObjectPtr.h"

class UAssetImportTask;
class UInterchangeBaseNodeContainer;

// manage_asset import puts everything a file makes in the call's destination folder. Interchange's glTF pipeline asset
// (and any project pipeline that sets them) adds a folder named after the scene and one per asset type
// (<dest>/<Scene>/StaticMeshes, .../Materials): the mesh missed its destination, the occupied-destination check looked
// in the wrong place, and a second import replaced the first without overwrite. While one of these lives, the task runs
// the pipelines Interchange would have chosen for the file (the project's default stack, or its list for the file's
// translator) with those two folder switches off, and nothing else changed, then UMcpImportNamesPipeline, which gives
// an asset of the file whose place in that one folder is taken a free name instead of writing over what is there, has
// a mesh written over with overwrite take the file's normals, and gives every mesh the call's nanite and materials. What Rig
// asks (takes alone, onto which skeleton, which physics asset) goes into the switches the file's own pipelines have for it. A task
// with a factory or options of its own is left alone, as is an engine without the pipeline override (it imports as
// before; Task.bReplaceExisting alone keeps what stands at a place).
struct FMcpImportIntoFolder
{
    explicit FMcpImportIntoFolder(UAssetImportTask& Task, int32 Nanite = INDEX_NONE, const FString& MaterialPrefix = FString(), const FMcpImportRig& Rig = FMcpImportRig());
    ~FMcpImportIntoFolder();

    // Each asset of the file whose place was taken, once the import has run.
    TArray<FMcpImportClash> Clashes() const;

    // The file's materials the project has none for at the call's materialPrefix.
    TArray<FString> NoMaterial() const;

    // The source data, the override and its pipelines: the task holds only paths to them, so they are kept until the
    // import has run.
    TArray<TStrongObjectPtr<UObject>> Held;

private:
    TWeakObjectPtr<UMcpImportClashes> Found;
};

// The importer reads the notes an earlier import left with the asset it writes over, and closes the editor where they hold no
// nodes, as those of a mesh of an old kit did (UE 5.7 to 5.9): such notes get an empty set. Nothing for any other asset.
void McpMendImportNotes(UObject* Asset);

#if MCP_IMPORT_INTO_FOLDER
/**
 * manage_asset import's materialPrefix: the project's own materials on what a file holds, in place of the file's. Hundreds
 * of models each came in with a material for every slot, compiled and saved, only to be taken off and deleted again. A
 * material the file calls Rust is the project's <prefix>Rust where there is one.
 */
namespace McpImportMaterials
{
/** Before anything is made: a material the project has is not made, nor a texture that only such a one reads. OutNone gets
 *  the names the project has none for, whose materials the import makes as ever. */
void Use(UInterchangeBaseNodeContainer& Nodes, const FString& Prefix, TArray<FString>& OutNone);

/** Once a mesh is made: its slots take the project's materials. The importer leaves a mesh written over its old ones; so does
 *  this one that somebody gave it: hands that wave and ice that slides came back as plain paint after each new version. */
void Dress(UObject* Mesh, const FString& Prefix);
} // namespace McpImportMaterials
#endif
