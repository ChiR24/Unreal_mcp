// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/McpMetaSoundRenderAssets.h"
#endif

// What the impact sound and adaptive music compilers check before they play or write a MetaSound: an output package
// with edits not saved yet is refused (a compile saves what it writes, which would save those edits with it, and taking
// its write back after a failure would lose them), and a path-restricted caller hears only what it may read.
namespace McpAudioGuards
{
/** False (UNSAVED_CHANGES) when the package at PackagePath is loaded with changes not saved yet; asked before anything
 *  changes and again just before the write. */
inline bool OutputIsSaved(const FString& PackagePath, FString& OutError)
{
    const UPackage* Package = FindPackage(nullptr, *PackagePath);
    if (Package && Package->IsDirty())
    {
        OutError = FString::Printf(TEXT("%s has changes that are not saved: save or revert them first. Nothing was changed."), *PackagePath);
        return false;
    }
    return true;
}

#if MCP_HAS_GRAPH_IR_METASOUND
/** False (PATH_NOT_PERMITTED) when a Sound Wave the render of Job plays (its graph's, the MetaSound graphs it references'
 *  and the job's own: PlayedWaves) is outside a path-restricted caller's paths; the reply does not name it. */
inline bool PermitsPlaying(const McpMetaSoundRender::FJob& Job, FString& OutError)
{
    for (const USoundWave* Wave : McpMetaSoundRender::PlayedWaves(Job))
    {
        if (Wave && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Wave))
        {
            OutError = TEXT("The graph plays a Sound Wave outside this caller's paths. Nothing was played.");
            return false;
        }
    }
    return true;
}
#endif
} // namespace McpAudioGuards
