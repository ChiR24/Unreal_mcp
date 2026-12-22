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

/**
 * Deletes the assets and folders named by `paths` (an array), `path` or its alias `assetPath`. An asset that
 * something outside the delete still references is kept and listed in referencedPaths unless `force` is true.
 */
bool UEngineWireSubsystem::HandleDeleteAssets(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  // What the records declare: the array `paths`, and `path` with its alias `assetPath` (reading only `path` once left a
  // contract-correct call with "No paths provided").
  TArray<FString> PathsToDelete = McpHandlerUtils::GetStringArrayField(Payload, TEXT("paths"));

  for (const TCHAR *StringField : {TEXT("path"), TEXT("assetPath")}) {
    FString SinglePath;
    if (Payload->TryGetStringField(StringField, SinglePath) &&
        !SinglePath.IsEmpty()) {
      PathsToDelete.AddUnique(SinglePath);
    }
  }

  if (PathsToDelete.Num() == 0) {
    SendAutomationError(Socket, RequestId, TEXT("No paths provided"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  TArray<FString> DeletedPaths;
  int32 DeletedAssets = 0; // a deleted folder is one path but every asset it held: "deletedCount": 1 for two
  TArray<FString> NotFoundPaths;
  TArray<FString> FailedToDeletePaths;
  TArray<FString> ReferencedPaths;

  // force was declared ("delete even when still referenced") and never read, so
  // a referenced asset was deleted and its referencers broke silently. Without
  // force, an asset something outside this delete references stays in place and
  // is listed under referencedPaths. Folders are deleted whole either way.
  const bool bForce = GetJsonBoolField(Payload, TEXT("force"), false);
  TArray<FString> DeleteSet;
  for (const FString &Path : PathsToDelete) {
    const FString Safe = SanitizeProjectRelativePath(Path);
    if (!Safe.IsEmpty()) { DeleteSet.Add(FPackageName::ObjectPathToPackageName(Safe)); }
  }
  TMap<FString, TArray<FString>> Kept;
  // A forced delete still breaks what referenced the asset (the editor clears those references to None): the
  // reply names each such referencer, so the caller knows which Blueprints and levels to fix or write again.
  TMap<FString, TArray<FString>> Broken;
  // Deleting the folder or map of the level that is open closes it, and the editor opens a new untitled one in its place.
  const UWorld *OpenBefore = McpHandlerUtils::GetEditorWorld();
  const FString OpenLevelBefore = OpenBefore ? OpenBefore->GetOutermost()->GetName() : FString();
  if (!bForce) {
    McpKeepOutsideReferenced(DeleteSet, [&](int32 Index, TArray<FString> &&Users) { Kept.Add(DeleteSet[Index], MoveTemp(Users)); });
  } else {
    for (const FString &Package : DeleteSet) {
      TArray<FString> Users = McpOutsideReferencers(Package, DeleteSet);
      if (Users.Num() > 0) { Broken.Add(Package, MoveTemp(Users)); }
    }
  }
  // A folder is deleted whole, forced or not: what outside it used its assets (an actor placed in the open level from
  // one of its Blueprints) breaks, and the reply names it, per asset.
  for (const FString &Package : DeleteSet) {
    if (!Broken.Contains(Package) && UEditorAssetLibrary::DoesDirectoryExist(Package)) {
      Broken.Append(McpOutsideReferencersOfFolder(Package, DeleteSet));
    }
  }
  // Assets a failed folder delete still removed: their users broke all the same.
  TArray<FString> GoneFromFailedFolders;

  int32 PathIndex = -1;
  for (const FString &Path : PathsToDelete) {
    ++PathIndex;
    const FString SafePath = SanitizeProjectRelativePath(Path);
    if (SafePath.IsEmpty()) { FailedToDeletePaths.Add(Path); continue; }

    // Check if it's a directory first (folder path)
    if (UEditorAssetLibrary::DoesDirectoryExist(SafePath)) {
      // Directory exists - use safe folder deletion with proper cleanup
      // CRITICAL for UE 5.7+: Use McpSafeDeleteFolder instead of UEditorAssetLibrary::DeleteDirectory
      // to prevent crashes during UWorld::CleanupWorld when deleting folders containing
      // AnimBlueprints, IKRigs, IKRetargeters, etc.
      TArray<FString> Remaining;
      // A folder of thousands of assets takes minutes: say which folder and how far through it, so the
      // caller (and a call refused meanwhile as EDITOR_BLOCKED) can tell the delete is moving.
      const auto Report = [this, &RequestId, &SafePath, PathIndex, Total = PathsToDelete.Num()](const FString &What, float Percent) {
        SendProgressUpdate(RequestId, (PathIndex + Percent / 100.0f) * 100.0f / Total,
                           FString::Printf(TEXT("deleting %s (folder %d of %d): %s"), *SafePath, PathIndex + 1, Total, *What));
      };
      TArray<FAssetData> InFolder;
      FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*SafePath), InFolder, /*bRecursive=*/true);
      // What was gone before this call is neither counted as deleted by it nor blamed on it below.
      McpSafeOperations::FolderDeleteInternal::LeaveOutStaleEntries(InFolder, FAssetRegistryModule::GetRegistry());
      if (McpSafeOperations::McpSafeDeleteFolder(SafePath, &Remaining, Report, DeleteSet))
      {
        // McpSafeDeleteFolder performs registry and filesystem verification itself.
        DeletedPaths.Add(SafePath);
        DeletedAssets += InFolder.Num();
      } else {
        // Name what survived, so a caller never has to list the folder again to find out.
        FailedToDeletePaths.Add(SafePath);
        for (const FString &Left : Remaining) { FailedToDeletePaths.Add(Left + TEXT(" (left in the deleted folder)")); }
        for (const FAssetData &Asset : InFolder) {
          const FString Package = Asset.PackageName.ToString();
          if (!McpAssetExists(Package) && !FPackageName::DoesPackageExist(Package)) { GoneFromFailedFolders.Add(Package); }
        }
      }
    } else if (McpAssetExists(SafePath) ||
               FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(SafePath))) {
      // The file counts as the asset too: a delete that left the .uasset behind
      // had already dropped it from the registry, so a retry answered "not
      // found" about an asset that came back on the next editor start.
      // And it counts as deleted only once that file is gone.
      if (const TArray<FString> *Referencers = Kept.Find(FPackageName::ObjectPathToPackageName(SafePath))) {
        ReferencedPaths.Add(FString::Printf(TEXT("%s (referenced by %s)"), *SafePath, *FString::Join(*Referencers, TEXT(", "))));
      } else if (McpSafeOperations::McpDeleteAssetAndFile(SafePath) ||
                 (!McpAssetExists(SafePath) &&
                  !FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(SafePath)))) {
        // The file fallback can answer false after the asset is already gone (a level did): what is left decides.
        DeletedPaths.Add(FPackageName::ObjectPathToPackageName(SafePath));
        ++DeletedAssets;
      } else {
        // Say what is left: a file kept on disk under a still-loaded package returns on the next editor start.
        FailedToDeletePaths.Add(McpAssetExists(SafePath) ? SafePath
            : SafePath + TEXT(" (gone from the Content Browser, but its file is still on disk because the package is still loaded; delete it again after an editor restart)"));
      }
    } else {
      // Asset/directory does not exist
      NotFoundPaths.Add(SafePath);
    }
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();

  // Return success only if at least one asset was deleted
  bool bSuccess = DeletedPaths.Num() > 0;
  Resp->SetBoolField(TEXT("success"), bSuccess);
  Resp->SetNumberField(TEXT("deletedCount"), DeletedAssets);
  // The receipt's changes[] reads deleted; with only a count, a delete reported that it changed nothing.
  Resp->SetArrayField(TEXT("deleted"), McpHandlerUtils::ToJsonStringArray(DeletedPaths));
  // Was a hardcoded false, so even a failed delete claimed the asset was gone.
  Resp->SetBoolField(TEXT("existsAfter"), FailedToDeletePaths.Num() > 0 || ReferencedPaths.Num() > 0);

  if (NotFoundPaths.Num() > 0) {
    Resp->SetArrayField(TEXT("notFoundPaths"), McpHandlerUtils::ToJsonStringArray(NotFoundPaths));
    Resp->SetNumberField(TEXT("notFoundCount"), NotFoundPaths.Num());
  }

  if (ReferencedPaths.Num() > 0) {
    Resp->SetArrayField(TEXT("referencedPaths"), McpHandlerUtils::ToJsonStringArray(ReferencedPaths));
    Resp->SetStringField(TEXT("referencedHint"), TEXT("Still-referenced assets were kept; pass force:true to delete them anyway (their referencers break)."));
  }

  TArray<FString> BrokenReferences;
  for (const TPair<FString, TArray<FString>> &Each : Broken) {
    if (GoneFromFailedFolders.Contains(Each.Key) ||
        DeletedPaths.ContainsByPredicate([&Each](const FString &D) { return Each.Key == D || Each.Key.StartsWith(D + TEXT("/")); })) {
      BrokenReferences.Add(FString::Printf(TEXT("%s (its references in %s are now None)"), *Each.Key, *FString::Join(Each.Value, TEXT(", "))));
    }
  }
  if (BrokenReferences.Num() > 0) {
    Resp->SetArrayField(TEXT("brokenReferences"), McpHandlerUtils::ToJsonStringArray(BrokenReferences));
    Resp->SetStringField(TEXT("brokenHint"), TEXT("deleted assets that these packages still used; set those references again (a recreated asset at the same path is not picked up)."));
  }

  const UWorld *OpenAfter = McpHandlerUtils::GetEditorWorld();
  const FString OpenLevelAfter = OpenAfter ? OpenAfter->GetOutermost()->GetName() : FString();
  if (!OpenLevelBefore.IsEmpty() && OpenLevelAfter != OpenLevelBefore) {
    Resp->SetStringField(TEXT("closedLevel"), OpenLevelBefore);
    Resp->SetStringField(TEXT("openLevel"), OpenLevelAfter);
  }

  if (FailedToDeletePaths.Num() > 0) {
    Resp->SetArrayField(TEXT("failedToDeletePaths"), McpHandlerUtils::ToJsonStringArray(FailedToDeletePaths));
    Resp->SetNumberField(TEXT("failedCount"), FailedToDeletePaths.Num());
  }

  if (bSuccess) {
    SendAutomationResponse(Socket, RequestId, true, TEXT("Assets deleted"), Resp, FString());
  } else {
    // Nothing was deleted - determine the reason
    FString ErrorMessage;
    FString ErrorCode;

    if (ReferencedPaths.Num() > 0) {
      ErrorMessage = FString::Printf(TEXT("No assets deleted. %d asset(s) are still referenced: %s. Pass force:true to delete anyway."),
                                      ReferencedPaths.Num(), *FString::Join(ReferencedPaths, TEXT("; ")));
      ErrorCode = TEXT("ASSET_REFERENCED");
    } else if (NotFoundPaths.Num() > 0 && FailedToDeletePaths.Num() == 0) {
      // All paths were not found
      ErrorMessage = FString::Printf(TEXT("No assets deleted. %d path(s) not found."), NotFoundPaths.Num());
      ErrorCode = TEXT("ASSET_NOT_FOUND");
    } else if (FailedToDeletePaths.Num() > 0 && NotFoundPaths.Num() == 0) {
      // All paths existed but deletion failed
      ErrorMessage = FString::Printf(TEXT("Failed to delete %d asset(s). They may be in use or locked."), FailedToDeletePaths.Num());
      ErrorCode = TEXT("DELETE_FAILED");
    } else {
      // Mixed: some not found, some failed to delete
      ErrorMessage = FString::Printf(TEXT("No assets deleted. %d path(s) not found, %d failed to delete."),
                                      NotFoundPaths.Num(), FailedToDeletePaths.Num());
      ErrorCode = TEXT("DELETE_FAILED");
    }

    SendAutomationResponse(Socket, RequestId, false, ErrorMessage, Resp, ErrorCode);
  }
  return true;
}

