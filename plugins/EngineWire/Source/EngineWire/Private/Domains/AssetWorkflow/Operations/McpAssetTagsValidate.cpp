// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"

#include "EditorAssetLibrary.h"

// A tag is a metadata entry whose value is true: set_metadata writes them, as its one undo step.
bool UEngineWireSubsystem::HandleSetTags(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();
  for (const FString &Tag : McpHandlerUtils::GetStringArrayField(Payload, TEXT("tags"))) {
    Metadata->SetStringField(Tag, TEXT("true"));
  }
  const TSharedPtr<FJsonObject> AsMetadata = MakeShared<FJsonObject>(*Payload);
  AsMetadata->SetObjectField(TEXT("metadata"), Metadata);
  return HandleSetMetadata(RequestId, AsMetadata, Socket);
}

/**
 * Handles requests to validate if an asset exists and can be loaded.
 *
 * @param RequestId Unique request identifier.
 * @param Payload JSON payload containing 'assetPath'.
 * @param Socket WebSocket connection.
 * @return True if handled.
 */
bool UEngineWireSubsystem::HandleValidateAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString SafeAssetPath;
  if (!McpReadAssetPathOrReply(this, Socket, RequestId, Payload, SafeAssetPath))
    return true;

  UObject *Asset = McpLoadAsset(SafeAssetPath);
  if (!Asset) {
    SendAutomationError(Socket, RequestId,
                        TEXT("Failed to load asset"),
                        TEXT("LOAD_FAILED"));
    return true;
  }

  bool bIsValid = true;
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetBoolField(TEXT("success"), bIsValid);
  Resp->SetStringField(TEXT("assetPath"), SafeAssetPath);
  Resp->SetBoolField(TEXT("isValid"), bIsValid);

  SendAutomationResponse(Socket, RequestId, true, TEXT("Asset validated"),
                         Resp, FString());
  return true;
}

