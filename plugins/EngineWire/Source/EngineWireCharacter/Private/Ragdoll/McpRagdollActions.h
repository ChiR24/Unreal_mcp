// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpRagdoll
{
/** animation_physics compile_ragdoll: the six-stage compiler written as a physics asset, then proved. */
bool HandleCompileRagdoll(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** animation_physics prove_ragdoll: any physics asset on its mesh through the five headless Chaos scenarios. */
bool HandleProveRagdoll(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpRagdoll
