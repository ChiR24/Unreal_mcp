// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Core/Security/McpReplyScope.h"
#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Misc/PackageName.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperations.h"

#include "Dom/JsonObject.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"
#include "Engine/World.h"

/**
 * Deletes the assets and folders named by `paths` (an array), `path` or its alias `assetPath`. An asset that
 * something outside the delete still references, and a folder holding one, is kept and listed in referencedPaths unless
 * `force` is true. A caller held to paths never breaks content outside them: what that content uses is kept, force or not.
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
  // is listed under referencedPaths, and so is a folder that holds one: deleted whole, it broke whoever used it.
  const bool bForce = GetJsonBoolField(Payload, TEXT("force"), false);
  // A folder written with a slash at its end (/Game/Kit/) is that folder: with it kept, the folder's own assets read as
  // users from outside.
  const auto SafePathOf = [](const FString &Path) { FString Safe = SanitizeProjectRelativePath(Path); Safe.RemoveFromEnd(TEXT("/")); return Safe; };
  TArray<FString> DeleteSet;
  for (const FString &Path : PathsToDelete) {
    const FString Safe = SafePathOf(Path);
    if (!Safe.IsEmpty()) { DeleteSet.Add(FPackageName::ObjectPathToPackageName(Safe)); }
  }
  TMap<FString, TArray<FString>> Kept;
  TMap<FString, TArray<FString>> KeptFolders;
  // A forced delete still breaks what referenced the asset (the editor clears those references to None): the
  // reply names each such referencer, so the caller knows which Blueprints and levels to fix or write again.
  TMap<FString, TArray<FString>> Broken;
  // Deleting the folder or map of the level that is open closes it, and the editor opens a new untitled one in its place.
  const UWorld *OpenBefore = McpHandlerUtils::GetEditorWorld();
  const FString OpenLevelBefore = OpenBefore ? OpenBefore->GetOutermost()->GetName() : FString();
  // A caller held to paths may not change content outside them, so it never breaks it: a folder holding an asset such
  // content uses is kept, and so is such an asset, forced or not (its users there told as one line, never named, by
  // McpOutsideReferencers). Force breaks only the users inside its paths. A caller held to no paths is not affected.
  McpKeepFoldersUsedOutsideCaller(DeleteSet, [&KeptFolders](const FString &Folder) { KeptFolders.Add(Folder, TArray<FString>{McpReplyScope::Placeholder}); });
  McpKeepOutsideReferenced(DeleteSet, [&](int32 Index, TArray<FString> &&Users) { Kept.Add(DeleteSet[Index], MoveTemp(Users)); },
                           &McpOutsideUsers, /*bOnlyOutsideCaller=*/bForce);
  if (bForce) {
    for (const FString &Package : DeleteSet) {
      TArray<FString> Users = McpOutsideReferencers(Package, DeleteSet);
      if (Users.Num() > 0) { Broken.Add(Package, MoveTemp(Users)); }
      // Of a folder: what outside it used its assets (an actor placed in the open level from one of its Blueprints), per asset.
      else if (UEditorAssetLibrary::DoesDirectoryExist(Package)) { Broken.Append(McpOutsideReferencersOfFolder(Package, DeleteSet)); }
    }
  }
  bool bUsedOutside = KeptFolders.Num() > 0;
  for (const TPair<FString, TArray<FString>> &Each : Kept) { bUsedOutside |= McpUsedOutsideCaller(Each.Value); }
  // What was kept (KeptFolders: for a caller held to paths), and what uses it, listed under referencedPaths.
  const auto Referenced = [&ReferencedPaths](const TMap<FString, TArray<FString>> &From, const FString &SafePath) {
    const TArray<FString> *Users = From.Find(FPackageName::ObjectPathToPackageName(SafePath));
    if (Users) { ReferencedPaths.Add(FString::Printf(TEXT("%s (referenced by %s)"), *SafePath, *FString::Join(*Users, TEXT(", ")))); }
    return Users != nullptr;
  };
  // Assets a failed folder delete still removed: their users broke all the same.
  TArray<FString> GoneFromFailedFolders;

  // One that uses another of these goes before it, so that if it cannot be deleted it still has what it needs.
  TArray<FString> Order;
  for (const FString &Path : PathsToDelete) {
    const FString Safe = SafePathOf(Path);
    if (Safe.IsEmpty()) { FailedToDeletePaths.Add(Path); } else { Order.AddUnique(Safe); }
  }
  TArray<TArray<int32>> Users; // of each, which others of them use it; a forced delete breaks users anyway
  Users.SetNum(Order.Num());
  for (int32 At = 0; !bForce && Order.Num() > 1 && At < Order.Num(); ++At) {
    const FString Package = FPackageName::ObjectPathToPackageName(Order[At]);
    for (const FString &User : McpOutsideUsers(Package, {Package})) {
      const int32 By = Order.IndexOfByPredicate([&User](const FString &Other) {
        const FString Path = FPackageName::ObjectPathToPackageName(Other);
        return User == Path || User.StartsWith(Path + TEXT("/")) || User.StartsWith(Path + TEXT(",")); // "<user>, which uses <asset>" of a folder
      });
      if (By != INDEX_NONE && By != At) { Users[At].AddUnique(By); }
    }
  }
  const TArray<int32> Rounds = McpDeleteRounds(Users);
  TArray<int32> Turns;
  for (int32 At = 0; At < Order.Num(); ++At) { Turns.Add(At); }
  Turns.StableSort([&Rounds](int32 A, int32 B) { return Rounds[A] < Rounds[B]; });
  const auto Stands = [](const FString &Safe) {
    return UEditorAssetLibrary::DoesDirectoryExist(Safe) || McpAssetExists(Safe) || FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Safe));
  };

  for (int32 PathIndex = 0; PathIndex < Turns.Num(); ++PathIndex) {
    const FString &SafePath = Order[Turns[PathIndex]];
    const FString Own = FPackageName::ObjectPathToPackageName(SafePath);
    // One that uses it had its turn and still stands (its delete failed): then this one stays as well.
    if (!Kept.Contains(Own) && Users[Turns[PathIndex]].ContainsByPredicate([&](int32 By) { return Turns.Find(By) < PathIndex && Stands(Order[By]); })) {
      TArray<FString> Still = McpOutsideUsers(Own, {Own});
      if (Still.Num() > 0) { Kept.Add(Own, MoveTemp(Still)); }
    }

    // Check if it's a directory first (folder path)
    if (UEditorAssetLibrary::DoesDirectoryExist(SafePath)) {
      if (Referenced(KeptFolders, SafePath) || Referenced(Kept, SafePath)) { continue; }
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
      if (McpSafeOperations::McpSafeDeleteFolder(SafePath, &Remaining, Report, DeleteSet, bForce))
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
      if (Referenced(Kept, SafePath)) {
        continue;
      }
      if (McpSafeOperations::McpDeleteAssetAndFile(SafePath) ||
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
    Resp->SetStringField(TEXT("referencedHint"), FString(TEXT("Still-referenced assets and folders were kept; pass force:true to delete them anyway (their referencers break)."))
                                                   + (bUsedOutside ? FString(TEXT(" ")) + McpUsedOutsideCallerNote : FString()));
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

  if ((!DeletedPaths.IsEmpty() || !GoneFromFailedFolders.IsEmpty()) && (!FailedToDeletePaths.IsEmpty() || !ReferencedPaths.IsEmpty())) {
    Resp->SetBoolField(TEXT("success"), false);
    Resp->SetArrayField(TEXT("removedFromPartialFolders"), McpHandlerUtils::ToJsonStringArray(GoneFromFailedFolders));
    SendAutomationResponse(Socket, RequestId, false, TEXT("Only part of the delete completed. Inspect the failed and retained paths before retrying."), Resp, TEXT("PARTIAL_FAILURE"));
  } else if (bSuccess) {
    SendAutomationResponse(Socket, RequestId, true, TEXT("Assets deleted"), Resp, FString());
  } else {
    // Nothing was deleted - determine the reason
    FString ErrorMessage;
    FString ErrorCode;

    if (ReferencedPaths.Num() > 0) {
      ErrorMessage = FString::Printf(TEXT("No assets deleted. %d still referenced: %s. %s"), ReferencedPaths.Num(),
                                     *FString::Join(ReferencedPaths, TEXT("; ")), bUsedOutside ? McpUsedOutsideCallerNote : TEXT("Pass force:true to delete anyway."));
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
