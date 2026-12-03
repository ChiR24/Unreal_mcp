// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// system_control query_result: a query on a big result kept behind its handle (MCP/Execute/Results), so a
// caller filters, sorts, groups, aggregates or diffs it without the call running again or the whole list entering its
// context. The reply says whether the editor changed since the result was made (stale).
namespace McpQueryResult
{
bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
