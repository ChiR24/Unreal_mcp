// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// The write-contract capabilities (McpWriteContracts.h): system_control mine_write_contracts, list_write_contracts and
// snapshot_objects.
namespace McpWriteContracts
{
/** Mines the trace runs into the project's contracts (off the game thread: it reads files and JSON only). */
bool HandleMine(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

/** The contracts a capability has, or how many each has, and whether traces and checks are on. */
bool HandleList(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

/** Reads named objects' saved state (transient properties left out) into a snapshot kept on disk, and compares it
 *  with an earlier one: after a save and a restart of the editor, every difference is a change that did not last. */
bool HandleSnapshot(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpWriteContracts
