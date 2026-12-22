// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;

// manage_ai verify_quests: whether every required quest can be finished, in some order of play and in every
// order (McpQuestGraph over the model checker, McpModelCheck). Quests come inline (quests[]) or as a Data Table's rows (dataTable),
// each with name, requires, forbids, grants and revokes (facts: names, tags or rows) and required / repeatable flags.
namespace McpQuests
{
bool Verify(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage, FString& OutCode);

bool HandleVerifyQuests(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpQuests
