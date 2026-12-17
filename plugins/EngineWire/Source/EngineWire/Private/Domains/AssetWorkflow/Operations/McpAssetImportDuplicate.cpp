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
#include "Domains/AssetWorkflow/Operations/McpImportLogCapture.h"
#include "Domains/AssetWorkflow/Operations/McpAssetCopyPrepare.h"
#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "EditorAssetLibrary.h"
#include "IAssetTools.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"


bool UEngineWireSubsystem::HandleImportAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString DestinationPath;
  Payload->TryGetStringField(TEXT("destinationPath"), DestinationPath);
  FString SourcePath;
  Payload->TryGetStringField(TEXT("sourcePath"), SourcePath);

  if (DestinationPath.IsEmpty() || SourcePath.IsEmpty()) {
    SendAutomationError(Socket, RequestId,
                        TEXT("sourcePath and destinationPath required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  FString ResolvedSourcePath;
  FString SourcePathError;
  if (!McpResolveProjectFilePath(
          SourcePath, ResolvedSourcePath, SourcePathError)) {
    SendAutomationResponse(
        Socket, RequestId, false, SourcePathError, nullptr,
        TEXT("SECURITY_VIOLATION"));
    return true;
  }

  // Verify source file exists
  if (!FPaths::FileExists(ResolvedSourcePath)) {
    SendAutomationError(
        Socket, RequestId,
        FString::Printf(TEXT("Source file not found: %s"), *SourcePath),
        TEXT("SOURCE_NOT_FOUND"));
    return true;
  }

  // Sanitize destination path
  FString SafeDestPath = SanitizeProjectRelativePath(DestinationPath);
  if (SafeDestPath.IsEmpty()) {
    SendAutomationResponse(Socket, RequestId, false,
                           McpPathRefusalMessage(TEXT("destinationPath"), DestinationPath), nullptr,
                           TEXT("INVALID_PATH"));
    return true;
  }

  const FMcpFbxImportOptions FbxOptions = McpReadFbxImportOptions(Payload);
  const bool bOverwrite = GetJsonBoolField(Payload, TEXT("overwrite"), false);
  // Declared and never read: an imported asset stayed an unsaved package.
  const bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);

  FString DestPath = FPaths::GetPath(SafeDestPath);
  FString DestName = FPaths::GetBaseFilename(SafeDestPath);

  // If destination is just a folder, use that
  if (FPaths::GetExtension(SafeDestPath).IsEmpty()) {
    DestPath = SafeDestPath;
    DestName = FPaths::GetBaseFilename(SourcePath);
  }

  // Sanitize DestName: UE asset names cannot contain spaces or dots
  DestName.ReplaceInline(TEXT(" "), TEXT("_"));
  DestName.ReplaceInline(TEXT("."), TEXT("_"));

  // Defer the import to the next tick to avoid TaskGraph recursion issues with
  // UE 5.7+ Interchange Framework. See issue #137.
  // RunOutsideTicker runs it on the editor's next tick, outside any TaskGraph
  // callback chain, inside the request's brackets again: the journal and a
  // restore point count what it makes as this server's (a run_script step's
  // import shows in its rollback's cleanupCall), and it saves for the caller.
  if (GEditor) {
    TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
    RunOutsideTicker(RequestId, TEXT("manage_asset import"),
        [WeakThis, RequestId, ResolvedSourcePath, DestPath, DestName, Socket,
         FbxOptions, bOverwrite, bSave]() {
          UEngineWireSubsystem *StrongThis = WeakThis.Get();
          if (!StrongThis) {
            return;
          }

          IAssetTools &AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
          UAutomatedAssetImportData *ImportData = NewObject<UAutomatedAssetImportData>();
          // The importer writes over an asset only with overwrite: on every engine it otherwise keeps what stands at a
          // place (a second mesh of the file named like one already in the folder), and where the stack can be set the
          // file's asset takes a free name instead (UMcpImportNamesPipeline).
          ImportData->bReplaceExisting = bOverwrite;
          ImportData->DestinationPath = DestPath;
          ImportData->Filenames = {ResolvedSourcePath};
          FString SetupError, SetupCode;
          ImportData->Factory = McpMakeFbxFactory(ImportData, FbxOptions, SetupError, SetupCode);
          // Every import: an asset at the destination is replaced only with overwrite.
          if (SetupError.IsEmpty()) {
            McpClearImportTarget(DestPath, DestName, ResolvedSourcePath,
                                 bOverwrite, SetupError, SetupCode, ImportData->Factory != nullptr);
          }
          if (!SetupError.IsEmpty()) {
            StrongThis->SendAutomationResponse(Socket, RequestId, false,
                                               SetupError, nullptr, SetupCode);
            return;
          }
          TArray<FString> ImporterLines;
          TArray<UObject *> ImportedAssets;
          TArray<FMcpImportClash> Clashes;
          {
            FMcpImportLogCapture Capture;
            ImportedAssets = McpImportAndCollect(AssetTools, ImportData, DestPath, DestName, Clashes);
            ImporterLines = Capture.Take();
          }

          // ImportAssetsAutomated can return nullptr entries, and its order puts no mesh first.
          UObject *Asset = McpPickPrimaryImport(ImportedAssets);

          if (Asset) {
            // A take asked alone that came out as something else keeps its own name (a mesh took the take's), and a
            // rename the editor refused fails the call: both answered success.
            FString Code;
            FString Problem = McpTakeProblem(FbxOptions, *Asset, ImportedAssets, Code);
            FString FinalAssetPath = Asset->GetPathName();
            // What the import made, by package, before the rename below: the clash warnings are judged by it.
            const TSet<FString> MadePackages = McpPackagesOf(ImportedAssets);
            const FString PrimaryWas = Asset->GetOutermost()->GetName();
            FString PrimaryIs;
            if (Problem.IsEmpty() && Asset->GetName() != DestName) {
              FAssetRenameData RenameData(Asset, DestPath, DestName);
              // After a rename the Asset pointer may be stale, so the path comes from the destination.
              const bool bRenamed = AssetTools.RenameAssets({RenameData});
              Code = bRenamed ? Code : TEXT("RENAME_FAILED");
              Problem = bRenamed ? Problem : FString::Printf(TEXT("The import came in as %s but could not take the name %s; it keeps its own."),
                                                               *FinalAssetPath, *(DestPath / DestName));
              FinalAssetPath = bRenamed ? McpToObjectPath(DestPath / DestName) : FinalAssetPath;
              PrimaryIs = bRenamed ? FString(FPackageName::ObjectPathToPackageName(FinalAssetPath)) : FString();
            }

            TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
            Resp->SetStringField(TEXT("assetPath"), FinalAssetPath);
            // Add verification data
            UObject *ImportedAsset = McpLoadAsset(FinalAssetPath);
            if (ImportedAsset) {
              McpHandlerUtils::AddVerification(Resp, ImportedAsset);
            }
            McpDescribeImport(ImportedAssets, Asset, ImportedAsset, Resp);
            // After McpDescribeImport, which sets the warnings: a mesh wound inside out is added to them.
            McpMeshCheck::AppendInsideOutWarnings(ImportedAssets, Resp);
            McpAppendClashWarnings(Clashes, MadePackages, PrimaryWas, PrimaryIs, Resp);
            Resp->SetBoolField(TEXT("saved"), bSave && McpSaveImports(ImportedAsset, Asset, ImportedAssets));
            StrongThis->SendAutomationResponse(Socket, RequestId, Problem.IsEmpty(),
                                               Problem.IsEmpty() ? FString(TEXT("Asset imported")) : Problem, Resp, Code);
          } else {
            // The importer's own words: Interchange says why it made nothing (no translator for the file, a pipeline
            // that produced nothing, a file it could not read).
            TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
            Details->SetArrayField(TEXT("importerMessages"), McpHandlerUtils::ToJsonStringArray(ImporterLines));
            StrongThis->SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Failed to import asset from '%s'%s"),
                *ResolvedSourcePath, *FMcpImportLogCapture::Why(ImporterLines)), Details, TEXT("IMPORT_FAILED"));
          }
        });
  } else {
    // Fallback: GEditor not available (shouldn't happen in editor context)
    SendAutomationError(Socket, RequestId,
                        TEXT("Editor not available for deferred import"),
                        TEXT("EDITOR_NOT_AVAILABLE"));
  }

  return true;
}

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

