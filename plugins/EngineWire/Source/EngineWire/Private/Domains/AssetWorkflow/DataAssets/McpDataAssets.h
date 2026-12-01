// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpDataAssets
{
/** manage_asset create_data_asset: a data asset of any UDataAsset class (the engine's or the project's), saved; its
 *  fields are then set with inspect set_property on the asset. */
bool HandleCreate(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpDataAssets
