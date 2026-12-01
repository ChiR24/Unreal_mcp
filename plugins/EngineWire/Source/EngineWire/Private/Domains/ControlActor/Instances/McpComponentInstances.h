// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// control_actor edit_component edit instances: the instances of a placed instanced static mesh component (ISM or
// HISM), as its Details panel's Instances array edits them. Each transform is added (location, rotation, scale), in the
// component's space or the world's (worldSpace); clear first removes every instance it has. One undo step.
namespace McpComponentInstances
{
bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find);
}
