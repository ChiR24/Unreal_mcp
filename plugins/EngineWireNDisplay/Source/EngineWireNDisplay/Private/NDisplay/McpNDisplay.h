// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class ADisplayClusterRootActor;
class UActorComponent;
class UDisplayClusterBlueprint;
class UDisplayClusterConfigurationData;
class UEngineWireSubsystem;

// nDisplay cluster configurations (manage_sequence verify_ndisplay_config, make_ndisplay_config). A config is read the
// way the cluster starts it: the primary node and its ports, each node's window on its host, each viewport's region in
// that window and its projection policy, whose parameters name components of the root actor (the mesh a viewport is
// warped onto, the camera it renders from) or another viewport.
namespace McpNDisplay
{
// The checks of Config against Components (the root actor's components by name). Problems: no_nodes, no_primary,
// port_clash, no_host, empty_window, window_overlap, empty_viewport, viewport_outside_window, viewport_overlap,
// no_projection, unknown_projection, missing_projection_target, missing_view_point, missing_calibration_file. Notes:
// single_node, idle_node, disabled_viewport, headless_node. One row per node.
TSharedPtr<FJsonObject> Verify(const UDisplayClusterConfigurationData& Config, const TMap<FString, const UActorComponent*>& Components, const FString& Name);

// The root actor's components by name, from a placed Actor or else from a config Blueprint.
TMap<FString, const UActorComponent*> ComponentsOf(const UDisplayClusterBlueprint* Blueprint, const ADisplayClusterRootActor* Actor);

bool HandleVerifyNDisplayConfig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeNDisplayConfig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpNDisplay
