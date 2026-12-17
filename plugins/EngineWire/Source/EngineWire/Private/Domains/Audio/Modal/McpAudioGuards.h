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

// What the impact sound, adaptive music and sweetener actions check before they play a MetaSound: a path-restricted
// caller hears only what it may read. (What a compile may write is McpAudioOutputs': its own outputs, saved.)
namespace McpAudioGuards
{
#if MCP_HAS_GRAPH_IR_METASOUND
/** False (PATH_NOT_PERMITTED) when anything the render of Job reaches is outside a path-restricted caller's paths
 *  (McpMetaSoundRender::Reachable: its graph and every asset that graph references, a Sound Wave, a MetaSound it plays
 *  as a node or a preset's parent, and all those reference in turn); the reply does not name it. */
inline bool PermitsPlaying(const McpMetaSoundRender::FJob& Job, FString& OutError)
{
    if (McpMetaSoundRender::Reachable(Job))
    {
        return true;
    }
    OutError = TEXT("The graph plays an asset outside this caller's paths (a Sound Wave, a MetaSound it plays as a node or a preset's parent, or another asset it names). Nothing was played.");
    return false;
}
#endif
} // namespace McpAudioGuards
