// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Algo/Count.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "UObject/GCObjectScopeGuard.h"
#include "Misc/Paths.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "AutomatedAssetImportData.h"
#include "Domains/AssetWorkflow/Operations/McpAssetFbxImportOptions.h"
#include "Domains/AssetWorkflow/Operations/McpAssetImportCollect.h"
#include "Domains/AssetWorkflow/Upload/McpAssetImportUpload.h"
#include "Domains/AssetWorkflow/Operations/McpImportLogCapture.h"
#include "Domains/AssetWorkflow/Operations/McpAssetCopyPrepare.h"
#include "Domains/AssetWorkflow/Materials/McpAssetMeshMatSlots.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetMeshCollision.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "Domains/Texture/McpTextureShared.h"
#include "Foundation/BridgeHelpers/Assets/McpMeshBuild.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "EditorAssetLibrary.h"
#include "IAssetTools.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"


bool UEngineWireSubsystem::HandleImportAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString DestinationPath;
  Payload->TryGetStringField(TEXT("destinationPath"), DestinationPath);
  FString SourcePath, UploadWhy, UploadCode;
  Payload->TryGetStringField(TEXT("sourcePath"), SourcePath);
  // A file sent with the call (sourceData) is written under the project first, and imported from there. Its folder goes
  // again with the last copy of Staged, unless the import made an asset (the file is then its source for reimport).
  TSharedPtr<McpImportUpload::FStaged> Staged;
  if (Payload->HasField(TEXT("sourceData"))) {
    Staged = SourcePath.IsEmpty() ? McpImportUpload::Write(Payload, SourcePath, UploadWhy, UploadCode) : nullptr;
    if (!Staged) {
      SendAutomationError(Socket, RequestId, UploadWhy.IsEmpty() ? TEXT("Give sourcePath or sourceData, not both.") : *UploadWhy,
                          UploadCode.IsEmpty() ? TEXT("INVALID_ARGUMENT") : *UploadCode);
      return true;
    }
  }
  if (DestinationPath.IsEmpty() || SourcePath.IsEmpty()) {
    SendAutomationError(Socket, RequestId, TEXT("destinationPath and sourcePath (or sourceData with fileName) required"), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  FString ResolvedSourcePath, SourcePathError;
  if (!McpResolveProjectFilePath(SourcePath, ResolvedSourcePath, SourcePathError)) {
    SendAutomationResponse(Socket, RequestId, false, SourcePathError, nullptr, TEXT("SECURITY_VIOLATION"));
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

  if (McpSafeOperations::IsEngineContentPackage(SafeDestPath / TEXT("Any"))) {
    SendAutomationError(Socket, RequestId,
        FString::Printf(TEXT("%s is in the engine's content, which every project on this engine shares: import into /Game."), *SafeDestPath),
        TEXT("ENGINE_CONTENT"));
    return true;
  }

  const FMcpImportRig Rig = McpReadImportRig(Payload);
  // The FBX importer reads no other file; Interchange has the same switches where an import can bring its own pipelines.
  const bool bFbx = Rig.Any() && FPaths::GetExtension(ResolvedSourcePath).Equals(TEXT("fbx"), ESearchCase::IgnoreCase);
  if (Rig.Any() && !bFbx && !MCP_IMPORT_INTO_FOLDER) {
    SendAutomationError(Socket, RequestId, TEXT("Before UE 5.7 the skeleton, animation and physics asset options go with an FBX alone: export the file as one. Nothing was imported."), TEXT("FEATURE_UNAVAILABLE"));
    return true;
  }
  const bool bOverwrite = GetJsonBoolField(Payload, TEXT("overwrite"), false);
  // Declared and never read: an imported asset stayed an unsaved package.
  const bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);
  const bool bArea = GetJsonBoolField(Payload, TEXT("preserveArea"), false);
  const int32 Nanite = !Payload->HasField(TEXT("nanite")) && !bArea ? INDEX_NONE : !GetJsonBoolField(Payload, TEXT("nanite"), true) ? 0 : bArea ? McpAssetNanite::KeepingArea : 1;

  const FString Collision = GetJsonStringField(Payload, TEXT("collisionType")).ToLower();
  if (!Collision.IsEmpty() && !McpMeshCollision::IsType(Collision)) {
    SendAutomationError(Socket, RequestId, FString::Printf(TEXT("collisionType '%s' is not box, sphere, capsule, complex or none"), *Collision), TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // What a picture is for, which the importer cannot see: a mask read as a colour is bent by its sRGB.
  TOptional<TextureCompressionSettings> Compression;
  const FString Compress = GetJsonStringField(Payload, TEXT("compressionSettings"));
  if (!Compress.IsEmpty()) {
    TArray<FString> Valid;
    const FString Unknown = McpTextureHandlers::ParseCompression(Compress, Compression.Emplace(TC_Default), Valid);
    if (!Unknown.IsEmpty()) {
      SendAutomationError(Socket, RequestId, Unknown, TEXT("INVALID_ARGUMENT"));
      return true;
    }
  }

  FString MaterialPrefix = GetJsonStringField(Payload, TEXT("materialPrefix")).TrimStartAndEnd();
  if (!MaterialPrefix.IsEmpty()) {
    const FString Safe = SanitizeProjectRelativePath(MaterialPrefix);
    if (Safe.IsEmpty() || bFbx || !MCP_IMPORT_INTO_FOLDER) {
      SendAutomationError(Socket, RequestId, Safe.IsEmpty() ? McpPathRefusalMessage(TEXT("materialPrefix"), MaterialPrefix)
          : FString(TEXT("materialPrefix goes with a plain import, not with an FBX's skeleton or animation options, on UE 5.7 and later.")),
          Safe.IsEmpty() ? TEXT("INVALID_PATH") : bFbx ? TEXT("INVALID_ARGUMENT") : TEXT("FEATURE_UNAVAILABLE"));
      return true;
    }
    MaterialPrefix = MaterialPrefix.EndsWith(TEXT("/")) && !Safe.EndsWith(TEXT("/")) ? Safe + TEXT("/") : Safe;
  }

  FString DestPath = FPaths::GetPath(SafeDestPath);
  FString DestName = FPaths::GetBaseFilename(SafeDestPath);

  // If destination is just a folder, use that
  const FString ObjectName = FPaths::GetExtension(SafeDestPath);
  if (ObjectName.IsEmpty()) {
    DestPath = SafeDestPath;
    DestName = FPaths::GetBaseFilename(SourcePath);
  } else if (!ObjectName.Equals(DestName, ESearchCase::IgnoreCase) && !ObjectName.Equals(FPaths::GetExtension(SourcePath), ESearchCase::IgnoreCase)) {
    // An asset carries its package's name, so /Game/Art/Farm.SM_Stump means SM_Stump in the folder Farm. Taken by its package it
    // made an asset Farm beside that folder, and the file's twelve materials with it.
    if (!UEditorAssetLibrary::DoesDirectoryExist(DestPath / DestName)) {
      SendAutomationError(Socket, RequestId,
          FString::Printf(TEXT("destinationPath names %s inside a package %s, but an asset carries its package's name: send %s/%s.%s, or a folder. Nothing was imported."),
                          *ObjectName, *DestName, *DestPath, *ObjectName, *ObjectName),
          TEXT("INVALID_PATH"));
      return true;
    }
    DestPath /= DestName;
    DestName = ObjectName;
  }

  // Sanitize DestName: UE asset names cannot contain spaces or dots
  DestName.ReplaceInline(TEXT(" "), TEXT("_"));
  DestName.ReplaceInline(TEXT("."), TEXT("_"));
  // What is one asset is named by a path that ends in the file's own name: /Game/Anims/A_Run for A_Run.fbx, a take alone, and
  // /Game/Textures/T_Sand for T_Sand.png. Taken for a folder it made T_Sand/T_Sand, and the next call found no T_Sand. A model, or
  // a file of materials, can want a folder of its own, and a folder that is there stays one.
  const bool bModel = FString(TEXT(" fbx obj glb gltf usd usda usdc usdz abc mtlx sbsar ")).Contains(TEXT(" ") + FPaths::GetExtension(SourcePath) + TEXT(" "));
  if ((Rig.TakesAlone() || !bModel) && FPaths::GetCleanFilename(DestPath).Equals(DestName, ESearchCase::IgnoreCase) &&
      !UEditorAssetLibrary::DoesDirectoryExist(DestPath)) {
    DestPath = FPaths::GetPath(DestPath);
  }

  // Defer the import to the next tick to avoid TaskGraph recursion issues with
  // UE 5.7+ Interchange Framework. See issue #137.
  // RunOutsideTicker runs it on the editor's next tick, outside any TaskGraph
  // callback chain, inside the request's brackets again: the journal and a
  // restore point count what it makes as this server's (a run_script step's
  // import shows in its rollback's cleanupCall), and it saves for the caller.
  if (GEditor) {
    TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
    RunOutsideTicker(RequestId, TEXT("manage_asset import"),
        [WeakThis, RequestId, ResolvedSourcePath, DestPath, DestName, Socket, Nanite,
         Collision, Compression, MaterialPrefix, Given = Rig, bFbx, bOverwrite, bSave, Staged]() {
          UEngineWireSubsystem *StrongThis = WeakThis.Get();
          if (!StrongThis) {
            return;
          }

          const FMcpMeshBuild Building; // of a mesh written over
          IAssetTools &AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
          UAutomatedAssetImportData *ImportData = NewObject<UAutomatedAssetImportData>();
          // The importer writes over an asset only with overwrite: on every engine it otherwise keeps what stands at a
          // place (a second mesh of the file named like one already in the folder), and where the stack can be set the
          // file's asset takes a free name instead (UMcpImportNamesPipeline).
          ImportData->bReplaceExisting = bOverwrite;
          ImportData->DestinationPath = DestPath;
          ImportData->Filenames = {ResolvedSourcePath};
          FString SetupError, SetupCode;
          FMcpImportRig Asked = Given;
          if (Asked.Load(SetupError, SetupCode) && bFbx) ImportData->Factory = McpMakeFbxFactory(ImportData, Asked);
          const FGCObjectScopeGuard KeepSkeleton(Asked.Skeleton), KeepPhysics(Asked.Physics);
          // A factory may write additional assets under source-derived names. Do not overwrite those either.
          if (ImportData->Factory) ImportData->bReplaceExisting = false;
          if (SetupError.IsEmpty()) {
            McpClearImportTarget(DestPath, DestName, ResolvedSourcePath,
                                 bOverwrite, SetupError, SetupCode, ImportData->Factory != nullptr);
          }
          if (!SetupError.IsEmpty()) {
            // Not for an uploaded file, which goes with the refusal.
            TSharedPtr<FJsonObject> Way;
            if (!Staged && ImportData->Factory && (SetupCode == TEXT("REPLACE_FAILED") || SetupCode == TEXT("DESTINATION_OCCUPIED"))) {
              const TSharedRef<FJsonObject> Reimport = MakeShared<FJsonObject>();
              Reimport->SetArrayField(TEXT("assetPaths"), McpHandlerUtils::ToJsonStringArray(TArray<FString>{DestPath / DestName}));
              Reimport->SetStringField(TEXT("sourceFile"), ResolvedSourcePath);
              Way = McpHandlerUtils::CreateResultObject();
              Way->SetObjectField(TEXT("nextCall"), McpHandlerUtils::MakeExecuteCall(TEXT("manage_asset"), TEXT("reimport"), Reimport));
            }
            StrongThis->SendAutomationResponse(Socket, RequestId, false,
                                               SetupError, Way, SetupCode);
            return;
          }
          // Cleanup can collect garbage. Keep the validated import and its factory alive through it.
          FGCObjectScopeGuard KeepImport(ImportData);
          McpHandlerUtils::UnloadIdleMeshes();
          TArray<FString> ImporterLines, NoMaterial;
          TArray<UObject *> ImportedAssets;
          TArray<FMcpImportClash> Clashes;
          {
            FMcpImportLogCapture Capture;
            ImportedAssets = McpImportAndCollect(AssetTools, ImportData, DestPath, DestName, Nanite, MaterialPrefix, Asked, Clashes, NoMaterial, !Collision.IsEmpty());
            ImporterLines = Capture.Take();
          }

          // ImportAssetsAutomated can return nullptr entries, and its order puts no mesh first.
          UObject *Asset = McpPickPrimaryImport(ImportedAssets);

          if (Asset) {
            if (Staged) {
              Staged->Keep();
            }
            // A take asked alone that came out as something else keeps its own name (a mesh took the take's), and a
            // rename the editor refused fails the call: both answered success.
            FString Code;
            FString Problem = McpTakeProblem(Asked, *Asset, ImportedAssets, Code);
            // Several movements out of one file keep the names they came in with: none of them is the one the call names.
            const int32 Takes = static_cast<int32>(Algo::CountIf(ImportedAssets, [](const UObject *Each) { return Each && Each->IsA<UAnimSequence>(); }));
            const bool bOwnNames = Asked.TakesAlone() && Takes > 1;
            FString FinalAssetPath = Asset->GetPathName();
            // What the import made, by package, before the rename below: the clash warnings are judged by it.
            const TSet<FString> MadePackages = McpPackagesOf(ImportedAssets);
            const FString PrimaryWas = Asset->GetOutermost()->GetName();
            FString PrimaryIs;
            if (Problem.IsEmpty() && !bOwnNames && Asset->GetName() != DestName) {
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
            if (Takes > 0) Resp->SetNumberField(TEXT("takes"), Takes);
            // Add verification data
            UObject *ImportedAsset = McpLoadAsset(FinalAssetPath);
            if (ImportedAsset) {
              McpHandlerUtils::AddVerification(Resp, ImportedAsset);
            }
            // Before the mesh is described and saved: every one of 107 later mesh_collision steps took off what an import had just made.
            int32 Replaced = 0;
            for (UObject *Each : Collision.IsEmpty() ? TArray<UObject *>() : ImportedAssets) {
              if (UStaticMesh *Mesh = Cast<UStaticMesh>(Each)) {
                Replaced += McpMeshCollision::GivenShapes(*Mesh);
                McpMeshCollision::Set(*Mesh, Collision);
              }
            }
            UTexture *Picture = Compression ? Cast<UTexture>(ImportedAsset) : nullptr;
            if (Picture) {
              McpTextureHandlers::SetCompression(*Picture, *Compression);
              Resp->SetStringField(TEXT("compressionSettings"), McpEnumName(*Compression));
            }
            McpDescribeImport(ImportedAssets, Asset, ImportedAsset, Resp);
            if (Compression && !Picture) {
              McpHandlerUtils::AppendWarning(Resp, TEXT("compressionSettings is for the import of a picture: the textures this file brought stay as the importer took them (texture.configure_texture changes one)."));
            }
            if (Replaced > 0) { // thirteen cars lost the bodies their files carry, and the reply said "imported"
              McpHandlerUtils::AppendWarning(Resp, FString::Printf(TEXT("The file brings %d collision shape(s) of its own (UCX_, UBX_ and the like), which collisionType %s took the place of: leave collisionType out to have them."), Replaced, *Collision));
            }
            McpAssetNanite::ForImport(ImportedAssets, Nanite, Resp);
            // The importer's line for each part of each mesh that has a triangle of no area: up to half of a reply. The check
            // below says it once a mesh, where it matters.
            StrongThis->ForgetCapturedMessages([](const FString &Line) { return Line.Contains(TEXT("degenerate triangles")); });
            // After McpDescribeImport, which sets the warnings: a mesh wound inside out is added to them.
            McpMeshCheck::AppendInsideOutWarnings(ImportedAssets, Resp);
            McpAppendClashWarnings(Clashes, MadePackages, PrimaryWas, PrimaryIs, Resp);
            if (NoMaterial.Num() > 0) {
              McpHandlerUtils::AppendWarning(Resp, FString::Printf(TEXT("The project has no material %s<name> for %s: the file's own were made for these."),
                                                                   *MaterialPrefix, *FString::Join(NoMaterial, TEXT(", "))));
            }
            const bool bSaved = Problem.IsEmpty() && bSave && McpSaveImports(ImportedAsset, Asset, ImportedAssets);
            // The project's own materials on what came in were flagged for it (UMcpImportNamesPipeline), not saved.
            for (UObject *Each : bSaved ? ImportedAssets : TArray<UObject *>()) {
              McpAssetNanite::SaveUsage(McpMeshMaterials::GiveUsages(Each));
            }
            Resp->SetBoolField(TEXT("saved"), bSaved);
            if (Problem.IsEmpty() && (!ImportedAsset || (bSave && !bSaved))) {
              Problem = TEXT("The import did not resolve or persist every requested asset. Inspect the imported assets before retrying.");
              Code = TEXT("IMPORT_INCOMPLETE");
            }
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
