// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpAssetBulkSelection.h"
#include "Domains/AssetWorkflow/Operations/McpAssetDeleteBlockers.h"
#include "Domains/AssetWorkflow/Rename/McpAssetRenameGuard.h"
#include "Domains/Level/Lifecycle/McpLevelDeletion.h"
#include "Domains/Level/Lifecycle/McpLevelPathSafety.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "Engine/World.h"
#include "UObject/Package.h"

#include "ObjectTools.h"
#include "Safety/McpSafeOperationsDeleteCompilation.h"
#include "Safety/McpSafeOperationsWorldDelete.h"

bool UEngineWireSubsystem::HandleBulkDeleteAssets(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  bool bFixupRedirectors = true;
  Payload->TryGetBoolField(TEXT("fixupRedirectors"), bFixupRedirectors);

  TArray<FString> AssetPaths;
  if (!McpCollectBulkAssetPaths(*this, RequestId, RequestingSocket, Payload, AssetPaths)) {
    return true;
  }
  // A World Partition level's actor and object packages are its own, deleted with it, never one by one.
  AssetPaths.RemoveAll([](const FString &Path) {
    return Path.Contains(TEXT("/__ExternalActors__/")) || Path.Contains(TEXT("/__ExternalObjects__/"));
  });
  // World Partition actor and object packages whose level is already gone (a level deleted before its own packages
  // went with it) are deleted with the folder they sit under.
  FString OrphanFolder = GetJsonStringField(Payload, TEXT("folderPath"));
  McpAssetPathCanonical::MapContentRootInline(OrphanFolder);
  OrphanFolder = Payload->HasField(TEXT("assetPaths")) ? FString() : SanitizeProjectRelativePath(OrphanFolder);
  const int32 OrphansDeleted = OrphanFolder.IsEmpty() ? 0 : McpSafeOperations::DeleteOrphanExternalPackages(OrphanFolder);
  if (AssetPaths.Num() == 0) {
    // deleted is a list on every path: a bare 0 here read as a different shape from the reply of a delete.
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("deleted"), TArray<TSharedPtr<FJsonValue>>());
    Result->SetNumberField(TEXT("requested"), 0);
    if (OrphansDeleted > 0) {
      Result->SetNumberField(TEXT("orphanExternalPackagesDeleted"), OrphansDeleted);
    }
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           OrphansDeleted > 0 ? FString::Printf(TEXT("Deleted %d actor and object packages of levels already gone"), OrphansDeleted)
                                              : FString(TEXT("No assets found")),
                           Result, FString());
    return true;
  }

  TArray<UObject *> ObjectsToDelete;
  TArray<FString> ValidPaths;

  for (const FString &AssetPath : AssetPaths) {
    const FString SafeAssetPath = SanitizeProjectRelativePath(AssetPath);
    if (!SafeAssetPath.IsEmpty() && McpAssetExists(SafeAssetPath)) {
      if (UObject *Asset = McpLoadAsset(SafeAssetPath)) {
        ObjectsToDelete.Add(Asset);
        ValidPaths.Add(SafeAssetPath);
      }
    }
  }

  // The engine deletes nothing at all when any asset of the batch is still referenced (FAssetDeleteModel::
  // CanDelete), and the reply said only BULK_DELETE_FAILED: one used mesh kept a whole folder. An asset
  // something outside this delete references is kept, named with what uses it, and the rest go.
  TArray<FString> DeleteSet;
  for (const FString &Path : ValidPaths) {
    DeleteSet.Add(FPackageName::ObjectPathToPackageName(Path));
  }
  TArray<TSharedPtr<FJsonValue>> Referenced;
  McpKeepOutsideReferenced(DeleteSet, [&](int32 Index, TArray<FString> &&Users) {
    TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
    Row->SetStringField(TEXT("path"), ValidPaths[Index]);
    Row->SetArrayField(TEXT("referencedBy"), McpHandlerUtils::ToJsonStringArray(Users));
    Referenced.Add(MakeShared<FJsonValueObject>(Row));
    ObjectsToDelete.RemoveAt(Index);
    ValidPaths.RemoveAt(Index);
  });
  if (ObjectsToDelete.Num() == 0 && Referenced.Num() > 0) {
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("deleted"), TArray<TSharedPtr<FJsonValue>>());
    Result->SetArrayField(TEXT("referenced"), Referenced);
    SendAutomationResponse(RequestingSocket, RequestId, false,
                           TEXT("Nothing was deleted: every asset is still used by others (referenced names them). Delete or retarget those first, or use manage_asset delete with force."),
                           Result, TEXT("ASSETS_REFERENCED"));
    return true;
  }
  if (ObjectsToDelete.Num() == 0 && OrphansDeleted > 0) {
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("deleted"), TArray<TSharedPtr<FJsonValue>>());
    Result->SetNumberField(TEXT("orphanExternalPackagesDeleted"), OrphansDeleted);
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           FString::Printf(TEXT("Deleted %d actor and object packages of levels already gone"), OrphansDeleted),
                           Result, FString());
    return true;
  }
  if (ObjectsToDelete.Num() == 0) {
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("success"), false);
    Result->SetStringField(TEXT("error"), TEXT("No valid assets found"));
    SendAutomationResponse(RequestingSocket, RequestId, false,
                           TEXT("No valid assets"), Result,
                           TEXT("NO_VALID_ASSETS"));
    return true;
  }

  // Never the engine's confirmation dialog: it is modal on the game thread and
  // nobody can answer it over MCP, so the call would hang the editor. The consent
  // grant on this destructive capability is the confirmation.
  McpSafeOperations::McpReleaseLoaderPins();
  // An asset held in memory (or by a package the registry missed) made the engine delete none of the batch: it is
  // kept, named with what holds it, and the rest go.
  // A level goes as manage_level delete deletes it: unloaded first (which releases what loading it made, such as a
  // landscape's info, which the engine's delete never does), its files and its World Partition actor packages removed,
  // and the saved levels that stream it cleaned. The open level is left to the engine's delete, which refuses it.
  bool bLevelDeleted = false;
  for (int32 Index = ObjectsToDelete.Num() - 1; Index >= 0; --Index) {
    const UWorld *World = Cast<UWorld>(ObjectsToDelete[Index]);
    const FString Package = World ? World->GetOutermost()->GetName() : FString();
    if (!World || McpLevelHandlers::IsCurrentEditorWorldPackage(Package)) {
      continue;
    }
    ObjectsToDelete.RemoveAt(Index);
    McpLevelHandlers::FMcpLevelDeleteOutcome Outcome;
    McpLevelHandlers::McpDeleteLevelPackage(Package, Outcome);
    bLevelDeleted |= Outcome.bDeleted;
  }
  // A level's files went with it (its _BuiltData): a batch naming a package that is gone deletes nothing.
  ObjectsToDelete.RemoveAll([](const UObject *Object) {
    return !IsValid(Object) || !FPackageName::DoesPackageExist(Object->GetOutermost()->GetName());
  });
  TArray<FMcpDeleteBlocker> Blockers = McpTakeOutDeleteBlockers(ObjectsToDelete);
  TArray<TSharedPtr<FJsonValue>> Held;
  for (FMcpDeleteBlocker &Blocker : Blockers) {
    TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
    Row->SetStringField(TEXT("path"), Blocker.Path);
    Row->SetArrayField(TEXT("heldBy"), McpHandlerUtils::ToJsonStringArray(Blocker.HeldBy));
    Held.Add(MakeShared<FJsonValueObject>(Row));
    const FString HeldPackage = FPackageName::ObjectPathToPackageName(Blocker.Path);
    ValidPaths.RemoveAll([&HeldPackage](const FString &Path) {
      return FPackageName::ObjectPathToPackageName(Path) == HeldPackage || Path == HeldPackage;
    });
  }
  const int32 EngineDeleted = ObjectsToDelete.Num() > 0
      ? ObjectTools::DeleteObjects(ObjectsToDelete, /*bShowConfirmation=*/false) : 0;

  // Scoped to the folders this call actually deleted from. Unscoped, the
  // fixup matched EVERY redirector in the project, so deleting one folder
  // dragged unrelated content through a referencer fixup -- slow, and far
  // wider a mutation than the caller asked for.
  if (bFixupRedirectors && (EngineDeleted > 0 || bLevelDeleted)) {
    TSet<FString> Folders;
    for (const FString &Path : ValidPaths) {
      const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
      if (!PackageName.IsEmpty()) {
        Folders.Add(FPackageName::GetLongPackagePath(PackageName));
      }
    }
    for (const FString &Folder : Folders) {
      int32 Found = 0;
      int32 Fixed = 0;
      McpAssetRename::FixupRedirectorsIn(Folder, Found, Fixed);
    }
  }

  // ObjectTools::DeleteObjects returns a count, not a list, and reporting
  // every attempted path as deleted told callers an asset was gone while it
  // was still on disk -- worse than saying nothing, because a caller that
  // trusts it skips the retry. Ask whether each one is actually gone.
  TArray<TSharedPtr<FJsonValue>> DeletedArray;
  TArray<TSharedPtr<FJsonValue>> RemainingArray;
  TArray<UObject *> LeftObjects;
  for (const FString &Path : ValidPaths) {
    if (!McpAssetExists(Path)) {
      DeletedArray.Add(MakeShared<FJsonValueString>(Path));
    } else if (UObject *Left = McpLoadAsset(Path)) {
      LeftObjects.Add(Left);
    } else {
      RemainingArray.Add(MakeShared<FJsonValueString>(Path));
    }
  }
  // An asset the engine left although the check before found nothing holding it (the engine refuses a whole batch
  // for one held asset) is asked again, so each one kept is named in held with what holds it; the rest stay remaining.
  TArray<FMcpDeleteBlocker> LateBlockers = McpTakeOutDeleteBlockers(LeftObjects);
  for (FMcpDeleteBlocker &Blocker : LateBlockers) {
    TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
    Row->SetStringField(TEXT("path"), Blocker.Path);
    Row->SetArrayField(TEXT("heldBy"), McpHandlerUtils::ToJsonStringArray(Blocker.HeldBy));
    Held.Add(MakeShared<FJsonValueObject>(Row));
  }
  for (const UObject *Left : LeftObjects) {
    RemainingArray.Add(MakeShared<FJsonValueString>(Left->GetPathName()));
  }

  // Counted from what is actually gone: the engine's own count leaves out the levels deleted as levels.
  const int32 DeletedCount = DeletedArray.Num() + OrphansDeleted;
  const int32 Requested = ValidPaths.Num() + Referenced.Num() + Held.Num();
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetBoolField(TEXT("success"), DeletedCount > 0);
  Result->SetArrayField(TEXT("deleted"), DeletedArray);
  Result->SetNumberField(TEXT("requested"), Requested);
  if (Held.Num() > 0) {
    Result->SetArrayField(TEXT("held"), Held);
  }
  if (OrphansDeleted > 0) {
    Result->SetNumberField(TEXT("orphanExternalPackagesDeleted"), OrphansDeleted);
  }
  if (RemainingArray.Num() > 0) {
    Result->SetArrayField(TEXT("remaining"), RemainingArray);
  }
  if (Referenced.Num() > 0) {
    Result->SetArrayField(TEXT("referenced"), Referenced);
  }

  FString Message = FString::Printf(TEXT("Deleted %d of %d assets"), DeletedCount, Requested);
  if (Referenced.Num() > 0) {
    Message += FString::Printf(TEXT("; %d kept because others use them (referenced)"), Referenced.Num());
  }
  if (Held.Num() > 0) {
    Message += FString::Printf(TEXT("; %d kept because something loaded holds them (held)"), Held.Num());
  }
  if (DeletedCount == 0) {
    // Nothing went although nothing on disk references them: something in memory still holds them.
    Message = TEXT("The engine deleted nothing: something loaded (an open level or asset editor) still holds them.");
  }
  SendAutomationResponse(RequestingSocket, RequestId, DeletedCount > 0, Message, Result,
                         DeletedCount > 0 ? FString() : TEXT("BULK_DELETE_FAILED"));
  return true;
}
