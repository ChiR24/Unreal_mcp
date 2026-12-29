// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/Import/McpImportBuildOnce.h"
#include "InterchangePipelineBase.h"

#include "McpImportNamesPipeline.generated.h"

// Engines where an import task hands Interchange the pipelines to run and the stack a file takes can be read (5.7 on):
// manage_asset import runs the file's own pipelines with their subfolders off (McpImportIntoFolder.cpp), then this one.
#ifndef MCP_IMPORT_INTO_FOLDER
#define MCP_IMPORT_INTO_FOLDER (MCP_HAS_INTERCHANGE_STACK_FROM_SOURCE && MCP_HAS_IMPORT_TASK_PIPELINE_OVERRIDE)
#endif

// An asset of the file whose place was taken: to be made under a free name (Made), not made (Made empty), or, for a
// material the file's own material pipeline matched by name (Reused), not made because the file's meshes use the one
// there. With overwrite (Earlier), an asset sent back to the free name an earlier import of the same file gave it: Made
// is that asset, Taken the asset's own place. Made is what the pipeline planned; the caller checks what the import made.
// Of a mesh written over another (Normals), Taken is that mesh, which was set to compute its normals and takes the file's now.
struct FMcpImportClash
{
    FString Kind;         // the asset's class, e.g. StaticMesh
    FString Name;         // its name in the file
    FString Taken;        // the package already there, left as it was
    FString Made;         // the package the file's asset is to be made as
    bool bReused = false;
    bool bEarlier = false;
    bool bNormals = false;
};

/** What one import's names pipeline found, held by the call: Interchange runs a copy of the pipeline, and a reference
 * from the pipeline to itself would be duplicated into a reference to the copy. */
UCLASS(Transient)
class UMcpImportClashes : public UObject
{
    GENERATED_BODY()

public:
    TArray<FMcpImportClash> Clashes;

    /** With materialPrefix: the file's materials the project has none for (McpImportIntoFolder.h). */
    TArray<FString> NoMaterial;

    /** The meshes the import makes. */
    FMcpImportBuildOnce Once;
};

/**
 * The last pipeline of manage_asset import's stack. It runs after the file's own pipelines have named every asset the
 * import makes and before any is made, and gives an asset whose place is already taken a free name in the same folder,
 * <destination name>_<its name>. With every asset of a file in the destination folder, a second mesh named like one
 * already there (Blender's "Cube", or the user's own SM_Table) was written over and saved, and a texture named like one
 * already there was dropped, its material taking the old one. A taken place is kept only for the destination asset
 * itself, which the caller judges (DESTINATION_OCCUPIED, or overwrite), and with overwrite for an asset that the same
 * node of an earlier import of this same file made there; with overwrite an asset an earlier import of the file made
 * under a free name is replaced there too, even once its own name is free, never at another asset's own place. A
 * material the file's material pipeline matched by name to one already there (Interchange's Reuse Existing Materials)
 * is not made at all, and is only reported. All goes to Report.
 *
 * Once a static mesh is made and before it is built, one written over another takes the file's normals, as a mesh made
 * new does: the engine keeps the build settings of the mesh there, and one set to compute its normals (as
 * convert_to_static_mesh once left every mesh) threw the file's away at each build, which for a Nanite mesh with many
 * triangles of no area took minutes as well. The call's nanite is set there too, and the importer's own second build is
 * spared (McpImportBuildOnce.h): the mesh is built once.
 */
UCLASS(Transient, NotBlueprintable, HideDropdown)
class UMcpImportNamesPipeline : public UInterchangePipelineBase
{
    GENERATED_BODY()

public:
    /** The file imported, as an absolute path. */
    UPROPERTY()
    FString SourceFile;

    /** The name the call gives the asset at its destination. */
    UPROPERTY()
    FString PrimaryName;

    /** The call's overwrite. */
    UPROPERTY()
    bool bOverwrite = false;

    /** The call's nanite, as McpAssetNanite::Switch takes it, INDEX_NONE as the importer has it (on for a new mesh, one written over as it was). */
    UPROPERTY()
    int32 Nanite = INDEX_NONE;

    /** The call's materialPrefix, empty for none: where the project's materials for the file's are (McpImportIntoFolder.h). */
    UPROPERTY()
    FString MaterialPrefix;

    /** Where the assets whose place was taken are listed. */
    UPROPERTY()
    TObjectPtr<UMcpImportClashes> Report;

#if MCP_IMPORT_INTO_FOLDER
    /** It names this one import's assets: a reimport of what it made runs the pipelines stored with the asset, not it. */
    virtual bool SupportReimport() const override { return false; }

    /** It reads the asset registry and loads what stands at a taken place: the game thread only. */
    virtual bool CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask) override { return false; }

protected:
    virtual void ExecutePipeline(UInterchangeBaseNodeContainer* BaseNodeContainer, const TArray<UInterchangeSourceData*>& SourceDatas,
                                 const FString& ContentBasePath) override;
    virtual void ExecutePostFactoryPipeline(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FString& NodeKey, UObject* CreatedAsset,
                                            bool bIsAReimport) override;
#endif
};
