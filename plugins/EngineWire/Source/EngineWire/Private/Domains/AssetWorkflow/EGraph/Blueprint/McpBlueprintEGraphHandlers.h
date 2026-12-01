// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// manage_asset actions over the Blueprint e-graph (McpBlueprintEGraph.h).
namespace McpBlueprintEGraph
{
/** simplify_blueprint_graph: pure math simplified by equality saturation, checked on a compiled twin by running it. */
bool HandleSimplify(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpBlueprintEGraph
