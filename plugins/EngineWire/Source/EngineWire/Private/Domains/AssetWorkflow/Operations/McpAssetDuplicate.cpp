// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "AutomatedAssetImportData.h"
#include "Domains/AssetWorkflow/Operations/McpAssetFbxImportOptions.h"
#include "Domains/AssetWorkflow/Operations/McpAssetImportCollect.h"
#include "Domains/AssetWorkflow/Upload/McpAssetImportUpload.h"
#include "Domains/AssetWorkflow/Operations/McpImportLogCapture.h"
#include "Domains/AssetWorkflow/Operations/McpAssetCopyPrepare.h"
#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "EditorAssetLibrary.h"
#include "IAssetTools.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"


bool UEngineWireSubsystem::HandleDuplicateAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString SourcePath;
  Payload->TryGetStringField(TEXT("sourcePath"), SourcePath);
  FString DestinationPath;
  Payload->TryGetStringField(TEXT("destinationPath"), DestinationPath);
  FString NewName;
  Payload->TryGetStringField(TEXT("newName"), NewName);
  NewName.TrimStartAndEndInline();
  // newName alone copies beside the source; it was refused for want of a destinationPath.
  if (DestinationPath.IsEmpty() && !NewName.IsEmpty()) DestinationPath = FPaths::GetPath(SourcePath);

  if (SourcePath.IsEmpty() || DestinationPath.IsEmpty()) {
    SendAutomationError(Socket, RequestId,
                        TEXT("sourcePath and destinationPath (or newName) required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // A bare destination name stays beside the source.
  DestinationPath = McpHandlerUtils::ResolveSiblingAssetPath(SourcePath, DestinationPath);

  // The published schema is {sourcePath, destinationPath: folder, newName}.
  // Passing a folder straight to DuplicateAsset used to "succeed" while
  // creating nothing usable (the folder name became the asset name), so
  // resolve folder + newName (or the source's own name) to a full asset path.
  // With newName the folder need not exist yet: a not-yet-created "/Game/X/FX" used to lose its last
  // segment and land the copy in "/Game/X". Only an existing asset there means a full asset path.
  const bool bDestinationIsFolder =
      UEditorAssetLibrary::DoesDirectoryExist(DestinationPath) || DestinationPath.EndsWith(TEXT("/")) ||
      (!NewName.IsEmpty() && !McpAssetExists(DestinationPath));
  if (!NewName.IsEmpty()) {
    const FString Folder = bDestinationIsFolder
                               ? DestinationPath
                               : FPaths::GetPath(DestinationPath);
    DestinationPath = Folder / NewName;
  } else if (bDestinationIsFolder) {
    DestinationPath = DestinationPath / FPaths::GetBaseFilename(SourcePath);
  }

  const FString SourcePathAsGiven = SourcePath;
  const FString DestinationPathAsGiven = DestinationPath;
  SourcePath = SanitizeProjectRelativePath(SourcePath);
  DestinationPath = SanitizeProjectRelativePath(DestinationPath);
  if (SourcePath.IsEmpty() || DestinationPath.IsEmpty()) {
    SendAutomationResponse(Socket, RequestId, false,
                           SourcePath.IsEmpty() ? McpPathRefusalMessage(TEXT("sourcePath"), SourcePathAsGiven)
                                                : McpPathRefusalMessage(TEXT("destinationPath"), DestinationPathAsGiven),
                           nullptr, TEXT("SECURITY_VIOLATION"));
    return true;
  }

  // The destination may have been derived here (newName beside the source's parent), after the gate looked: a
  // path-restricted caller's copy lands only inside its prefixes.
  if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(DestinationPath)) {
    SendAutomationResponse(Socket, RequestId, false,
                           FString::Printf(TEXT("%s is outside the caller's allowed paths; nothing was duplicated."), *DestinationPath),
                           nullptr, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }

  // If the source path is a directory, perform a deep duplication of all
  // assets under that folder into the destination folder, preserving
  // relative structure.
  if (UEditorAssetLibrary::DoesDirectoryExist(SourcePath)) {
    // Ensure the destination root exists
    UEditorAssetLibrary::MakeDirectory(DestinationPath);

    FAssetRegistryModule &AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*SourcePath));
    Filter.bRecursivePaths = true;

    // NOTE: ScanPathsSynchronous() was removed to prevent GameThread blocking.
    // Asset listing uses cached AssetRegistry data exclusively.
    // LIMITATION: Assets not yet indexed by the editor's background scanner
    // will NOT appear. Use Content Browser "Rescan".
    TArray<FAssetData> Assets;
    AssetRegistryModule.Get().GetAssets(Filter, Assets);

    int32 DuplicatedCount = 0;
    TArray<TSharedPtr<FJsonValue>> Refused;  // each copy the checks refused, with why
    int32 SavedCount = 0;
    for (const FAssetData &Asset : Assets) {
      // PackageName is the long package path (e.g.,
      // /Game/Tests/DeepCopy/Source/M_Source)
      const FString SourceAssetPath = Asset.PackageName.ToString();

      if (!SourceAssetPath.StartsWith(SourcePath)) {
        continue; // should not happen for the filtered set, but skip if it does
      }
      const FString RelativePath = SourceAssetPath.RightChop(SourcePath.Len());

      const FString TargetAssetPath = DestinationPath + RelativePath; // preserves any subfolders
      const FString TargetFolderPath = FPaths::GetPath(TargetAssetPath);
      if (!TargetFolderPath.IsEmpty()) {
        UEditorAssetLibrary::MakeDirectory(TargetFolderPath);
      }

      // A duplicate lives only in memory until saved; unsaved, it was gone after the next editor start.
      FString CopyError, CopyCode;
      if (UObject *Copy = McpDuplicateAssetChecked(SourceAssetPath, TargetAssetPath, CopyError, CopyCode)) {
        McpPrepareAssetCopy(SourceAssetPath, Copy);
        ++DuplicatedCount;
        SavedCount += McpSafeAssetSave(Copy) ? 1 : 0;
      } else {
        Refused.Add(MakeShared<FJsonValueString>(CopyError));
      }
    }

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    const bool bSuccess = DuplicatedCount > 0;
    Resp->SetBoolField(TEXT("success"), bSuccess);
    Resp->SetStringField(TEXT("sourcePath"), SourcePath);
    Resp->SetStringField(TEXT("destinationPath"), DestinationPath);
    // Against assetCount, a short duplicatedCount names copies refused because the destination was taken.
    Resp->SetNumberField(TEXT("assetCount"), Assets.Num());
    Resp->SetNumberField(TEXT("duplicatedCount"), DuplicatedCount);
    Resp->SetNumberField(TEXT("savedCount"), SavedCount);
    Resp->SetArrayField(TEXT("refused"), Refused);

    if (bSuccess) {
      SendAutomationResponse(Socket, RequestId, true, TEXT("Folder duplicated"),
                             Resp, FString());
    } else {
      SendAutomationResponse(Socket, RequestId, false,
                             TEXT("No assets duplicated"), Resp,
                             TEXT("DUPLICATE_FAILED"));
    }
    return true;
  }

  // Fallback: single-asset duplication
  if (!McpAssetExists(SourcePath)) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Source asset not found: %s"), *SourcePath),
        TEXT("ASSET_NOT_FOUND"));
    return true;
  }

  if (McpAssetExists(DestinationPath)) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Destination asset already exists: %s"),
                        *DestinationPath),
        TEXT("DESTINATION_EXISTS"));
    return true;
  }

  FString DuplicateError, DuplicateCode;
  if (UObject *NewAsset = McpDuplicateAssetChecked(SourcePath, DestinationPath, DuplicateError, DuplicateCode)) {
    McpPrepareAssetCopy(SourcePath, NewAsset);
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("assetPath"), DestinationPath);
    Resp->SetBoolField(TEXT("saved"), McpSafeAssetSave(NewAsset));
    McpHandlerUtils::AddVerification(Resp, NewAsset);
    SendAutomationResponse(Socket, RequestId, true, TEXT("Asset duplicated"),
                           Resp, FString());
  } else {
    SendAutomationError(Socket, RequestId, DuplicateError, DuplicateCode);
  }
  return true;
}

