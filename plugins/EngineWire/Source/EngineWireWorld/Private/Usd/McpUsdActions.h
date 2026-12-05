// Copyright (c) 2025 EngineWire Contributors
//
// OpenUSD in the World pack (T038): manage_asset verify_usd checks a USD file, or the stage a USD Stage actor shows, and
// says whether it holds up (layers, references and assets resolve, composition is clean, units and up axis declared,
// OpenUSD's own validators pass, meshes sound as the engine imports them; live: a component per mesh where its prim is,
// each layer in step with its file). open_usd_stage puts a file in the level on a USD Stage actor; sync_usd_stage carries
// edits across (push saves the stage's edited layers, pull reloads layers whose file changed). Both verify after. The
// OpenUSD work is EngineWireUSD's (McpUsdBridge.h); these build the replies.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
struct FMcpUsdReport;

namespace McpUsdActions
{
/** The report as a reply body: verdict (ok or problems), the facts, problems and notes ({check, count, text, at}),
 *  and layerStates on a live stage. */
TSharedPtr<FJsonObject> ToJson(const FMcpUsdReport& Report);

bool HandleVerifyUsd(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleOpenUsdStage(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSyncUsdStage(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpUsdActions
