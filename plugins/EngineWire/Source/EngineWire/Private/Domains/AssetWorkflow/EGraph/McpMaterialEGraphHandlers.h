// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// manage_asset actions over the material e-graph (McpMaterialEGraph.h).
namespace McpMaterialEGraph
{
/** simplify_material_graph: equality saturation, extraction, measured on a twin, written back as graph IR ops. */
bool HandleSimplify(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** calibrate_material_costs: per-operator pixel shader instruction costs measured on this editor's shader platform. */
bool HandleCalibrate(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** find_equivalent_materials: materials equal in one shared e-graph, and static switches that select nothing. */
bool HandleFindEquivalent(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** share_material_parents: materials equal up to their constants as one parent with an instance each. */
bool HandleShareParents(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** suggest_material_functions: the subgraphs a set of materials repeats, by babble library learning. */
bool HandleSuggestFunctions(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpMaterialEGraph
