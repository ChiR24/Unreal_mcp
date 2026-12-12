// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Domains/AssetWorkflow/Rename/McpAssetRenameGuard.h"
#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Misc/PackageName.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperations.h"

#include "Dom/JsonObject.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"

bool UEngineWireSubsystem::HandleRenameAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString SourcePath;
  Payload->TryGetStringField(TEXT("sourcePath"), SourcePath);
  FString DestinationPath;
  Payload->TryGetStringField(TEXT("destinationPath"), DestinationPath);
  // rename {sourcePath, newName}: the destination is the same folder under the new name.
  if (DestinationPath.IsEmpty() && !SourcePath.IsEmpty()) {
    FString NewName;
    if (Payload->TryGetStringField(TEXT("newName"), NewName) && !NewName.TrimStartAndEnd().IsEmpty()) {
      FString ObjectPath = SourcePath;
      int32 DotIndex = INDEX_NONE;
      if (ObjectPath.FindChar(TEXT('.'), DotIndex)) {
        ObjectPath.LeftInline(DotIndex);
      }
      DestinationPath = FPackageName::GetLongPackagePath(ObjectPath) / NewName.TrimStartAndEnd();
    }
  }

  if (SourcePath.IsEmpty() || DestinationPath.IsEmpty()) {
    SendAutomationError(Socket, RequestId,
                        TEXT("sourcePath and destinationPath (or newName) required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // A bare destination name stays beside the source.
  DestinationPath = McpHandlerUtils::ResolveSiblingAssetPath(SourcePath, DestinationPath);

  if (SourcePath.Contains(TEXT("/")) &&
      SanitizeProjectRelativePath(SourcePath).IsEmpty()) {
    SendAutomationResponse(Socket, RequestId, false,
                           McpPathRefusalMessage(TEXT("sourcePath"), SourcePath), nullptr,
                           TEXT("SECURITY_VIOLATION"));
    return true;
  }

  const FString DestinationPathAsGiven = DestinationPath;
  DestinationPath = SanitizeProjectRelativePath(DestinationPath);
  if (DestinationPath.IsEmpty()) {
    SendAutomationResponse(Socket, RequestId, false,
                           McpPathRefusalMessage(TEXT("destinationPath"), DestinationPathAsGiven), nullptr,
                           TEXT("SECURITY_VIOLATION"));
    return true;
  }

  // A folder moves with everything under it: rename {sourcePath: "/Game/Old", newName: "New"}.
  FString SourceFolder = SanitizeProjectRelativePath(SourcePath);
  SourceFolder.RemoveFromEnd(TEXT("/"));
  if (!SourceFolder.IsEmpty() && !McpAssetExists(SourceFolder) &&
      UEditorAssetLibrary::DoesDirectoryExist(SourceFolder)) {
    FString DestinationFolder = DestinationPath;
    DestinationFolder.RemoveFromEnd(TEXT("/"));
    return McpAssetRename::HandleMoveFolder(this, RequestId, SourceFolder, DestinationFolder, Socket);
  }

  // Resolve source path to ensure it matches a real asset
  FString ResolvedSourcePath = ResolveAssetPath(SourcePath);
  if (ResolvedSourcePath.IsEmpty()) {
    // If resolution failed, fall back to original for strict check
    ResolvedSourcePath = SourcePath;
  }

  const FString ResolvedSourcePathAsGiven = ResolvedSourcePath;
  ResolvedSourcePath = SanitizeProjectRelativePath(ResolvedSourcePath);
  if (ResolvedSourcePath.IsEmpty()) {
    SendAutomationResponse(Socket, RequestId, false,
                           McpPathRefusalMessage(TEXT("sourcePath"), ResolvedSourcePathAsGiven), nullptr,
                           TEXT("SECURITY_VIOLATION"));
    return true;
  }

  if (!McpAssetExists(ResolvedSourcePath)) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Source asset not found: %s"), *SourcePath),
        TEXT("ASSET_NOT_FOUND"));
    return true;
  }

  if (McpAssetExists(DestinationPath)) {
    SendAutomationError(Socket, RequestId,
                        FString::Printf(TEXT("'%s' already exists"), *DestinationPath),
                        TEXT("DESTINATION_EXISTS"));
    return true;
  }
  // Settings that point at the asset (default map, game mode, input contexts) follow it; the plain
  // engine rename refused silently whenever one did.
  const FString DestinationPackage = FPackageName::ObjectPathToPackageName(DestinationPath);
  TArray<FAssetRenameData> RenameData;
  RenameData.Emplace(McpLoadAsset(ResolvedSourcePath),
                     FPackageName::GetLongPackagePath(DestinationPackage),
                     FPackageName::GetShortName(DestinationPackage));
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  FString Failure;
  if (RenameData[0].Asset.IsValid() && McpAssetRename::RenameWithSettingsFollow(RenameData, Resp, Failure)) {
    Resp->SetStringField(TEXT("assetPath"), DestinationPackage);
    if (UObject* RenamedAsset = McpLoadAsset(DestinationPackage)) {
      McpHandlerUtils::AddVerification(Resp, RenamedAsset);
    }
    SendAutomationResponse(Socket, RequestId, true, TEXT("Asset renamed"), Resp, FString());
  } else {
    SendAutomationResponse(Socket, RequestId, false,
                           Failure.IsEmpty() ? FString::Printf(TEXT("Could not load %s"), *ResolvedSourcePath) : Failure,
                           Resp, TEXT("RENAME_FAILED"));
  }
  return true;
}
