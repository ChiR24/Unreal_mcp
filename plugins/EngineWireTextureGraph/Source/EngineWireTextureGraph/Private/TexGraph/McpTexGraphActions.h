// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpTexGraph
{
/** manage_geometry compile_texture_graph: nodes [{id, type, name, params, inputs, settings}] compiled (ordered, dead
 *  nodes dropped, duplicates merged) into the Texture Graph at outputPath, proved against what the engine holds, and
 *  with export true rendered to textures in exportFolder. */
bool HandleCompileTextureGraph(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpTexGraph
