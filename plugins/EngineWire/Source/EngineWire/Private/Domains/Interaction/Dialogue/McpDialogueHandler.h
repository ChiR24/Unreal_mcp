// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;

// manage_interaction verify_dialogue (T054): a branching conversation, inline (nodes[]) or a Data Table's rows (one
// node a row, its choices an array of structs), played every way by McpDialogueGraph: nodes no play reaches, dead ends,
// loops the player cannot leave, endings never reached, and lines longer than maxLineChars.
namespace McpDialogue
{
bool Verify(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage, FString& OutCode);

bool HandleDialogueAction(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction,
                          const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpDialogue
