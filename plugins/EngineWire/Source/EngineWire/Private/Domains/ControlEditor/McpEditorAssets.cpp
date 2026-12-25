#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Core/Security/McpReplyJudge.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCompensationReceipt.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Safety/McpSafeOperationsRenderGuard.h"

bool UEngineWireSubsystem::HandleControlEditorOpenAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString AssetPath;
  if (!McpReadRequiredField(this, Socket, RequestId, Payload, TEXT("assetPath"), AssetPath))
    return true;

  const FString AssetPathAsGiven = AssetPath;
  AssetPath = SanitizeProjectRelativePath(AssetPath);
  if (AssetPath.IsEmpty()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("SECURITY_VIOLATION"),
                              McpPathRefusalMessage(TEXT("assetPath"), AssetPathAsGiven), nullptr);
    return true;
  }

  UAssetEditorSubsystem *AssetEditorSS =
      GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
  if (!AssetEditorSS) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("SUBSYSTEM_MISSING"),
                              TEXT("AssetEditorSubsystem not available"), nullptr);
    return true;
  }

  FAssetData Found;
  if (!McpAssetExists(AssetPath, &Found)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("ASSET_NOT_FOUND"),
                              TEXT("Asset not found"), nullptr);
    return true;
  }
  // A level's editor is the level editor: opening one replaces the open level (LoadMap), past open_level's write scope
  // and its guard for unsaved changes, so this read leaves levels to control_editor open_level.
  if (McpSafeOperations::IsWorldAsset(Found)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("LEVEL_ASSET"),
                              FString::Printf(TEXT("%s is a level: opening it would replace the level open in the editor. "
                                                   "Open it with control_editor open_level, which keeps unsaved changes from "
                                                   "being lost. Nothing was opened."), *AssetPath), nullptr);
    return true;
  }

  UObject *Asset = McpLoadAsset(AssetPath);
  if (!Asset) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("LOAD_FAILED"),
                              TEXT("Failed to load asset"), nullptr);
    return true;
  }

  // An editor started with -nullrhi opens asset editors too (its windows are drawn by the null renderer): it used to
  // load the asset only and answer success ("editor window skipped"), keeping a list of its own for close_asset. Where
  // closing one there would end the editor, none is opened.
  if (!McpHandlerUtils::CanOpenEditorWindows()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_RENDERER"), McpHandlerUtils::EditorWindowsRefused, nullptr);
    return true;
  }
  ULevelSequence *Sequence = Cast<ULevelSequence>(Asset);
  const bool bOpened = Sequence ? McpSequence::OpenForCall(Sequence) : AssetEditorSS->OpenEditorForAsset(Asset);

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetBoolField(TEXT("success"), bOpened);
  Resp->SetStringField(TEXT("assetPath"), AssetPath);

  if (bOpened) {
    SendAutomationResponse(Socket, RequestId, true, TEXT("Asset opened"), Resp,
                           FString());
  } else {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("OPEN_FAILED"),
                              TEXT("Failed to open asset editor"), Resp);
  }
  return true;
}

bool UEngineWireSubsystem::HandleControlEditorCloseAsset(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString AssetPath;
  if (!McpReadRequiredField(this, Socket, RequestId, Payload, TEXT("assetPath"), AssetPath))
    return true;

  const FString AssetPathAsGiven = AssetPath;
  AssetPath = SanitizeProjectRelativePath(AssetPath);
  if (AssetPath.IsEmpty()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("SECURITY_VIOLATION"),
                              McpPathRefusalMessage(TEXT("assetPath"), AssetPathAsGiven), nullptr);
    return true;
  }

  UAssetEditorSubsystem* AssetEditorSS = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
  if (!AssetEditorSS) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("SUBSYSTEM_MISSING"),
                              TEXT("AssetEditorSubsystem unavailable"), nullptr);
    return true;
  }

  // Only an asset already in memory can have an editor open, so it is found,
  // never loaded: loading it just to close it cost a full load for nothing.
  const FString ObjectPath = McpToObjectPath(AssetPath);
  UObject* Asset = FindObject<UObject>(nullptr, *ObjectPath);
  // CloseAllEditorsForAsset returns how many it closed; "Asset editor closed"
  // used to come back whether or not one was open.
  const int32 Closed = Asset ? AssetEditorSS->CloseAllEditorsForAsset(Asset) : 0;
  if (Closed == 0) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("EDITOR_NOT_OPEN"),
                              FString::Printf(TEXT("No editor is open for %s; nothing was closed"), *AssetPath),
                              nullptr);
    return true;
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("assetPath"), AssetPath);
  Resp->SetNumberField(TEXT("editorsClosed"), Closed);
  SendAutomationResponse(Socket, RequestId, true, TEXT("Asset editor closed"), Resp, FString());
  return true;
}

bool UEngineWireSubsystem::HandleControlEditorSaveAll(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (McpMovieRenderRunning()) {
    SendAutomationError(Socket, RequestId, McpMovieRenderRunningMessage(), TEXT("RENDER_IN_PROGRESS"));
    return true;
  }
  TArray<UPackage*> DirtyWorldPackages;
  TArray<UPackage*> DirtyContentPackages;
  FEditorFileUtils::GetDirtyWorldPackages(DirtyWorldPackages);
  FEditorFileUtils::GetDirtyContentPackages(DirtyContentPackages);

  bool bSuccess = true;
  int32 SavedWorldCount = 0;
  int32 SavedContentCount = 0;
  int32 SkippedCount = 0, EngineSkipped = 0;
  int32 TotalDirty = 0;
  TArray<FString> SkippedPackages;
  TArray<FString> FailedPackages;
  TSet<UPackage*> ProcessedPackages;

  // Each package lands independently and the ones that landed stay landed, so a
  // partial failure here has no rollback -- only a compensating next step.
  FMcpCompensationReceipt Receipt(TEXT("control_editor.save_all"));

  // assetPaths saves only those packages and leaves every other dirty one (work
  // someone has open elsewhere in the editor) as it is.
  TSet<FString> OnlyPackages;
  const TArray<TSharedPtr<FJsonValue>> *AssetPaths = nullptr;
  if (Payload.IsValid() && Payload->HasField(TEXT("assetPaths"))) {
    if (!Payload->TryGetArrayField(TEXT("assetPaths"), AssetPaths) || !AssetPaths || AssetPaths->IsEmpty()) {
      SendAutomationError(Socket, RequestId, TEXT("assetPaths must be non-empty; omit it to save all dirty packages."), TEXT("INVALID_ARGUMENT"));
      return true;
    }
    for (const TSharedPtr<FJsonValue> &Path : *AssetPaths) {
      if (!Path || Path->Type != EJson::String || Path->AsString().TrimStartAndEnd().IsEmpty()) {
        SendAutomationError(Socket, RequestId, TEXT("Each assetPaths entry must name a package."), TEXT("INVALID_ARGUMENT"));
        return true;
      }
      OnlyPackages.Add(FPackageName::ObjectPathToPackageName(Path->AsString()));
    }
  }
  int32 LeftDirty = 0;
  // Named, so a caller can tell its own unsaved work from someone else's without saving everything to find out.
  TArray<FString> LeftDirtyPackages;


  auto ProcessPackage = [&](UPackage* Package) {
    if (!Package || ProcessedPackages.Contains(Package)) {
      return;
    }
    ProcessedPackages.Add(Package);
    // A path-restricted caller saves only packages inside its prefixes. The rest stay dirty, and only its own are named
    // and counted: an actor's file beside its own level answers to that level, but how many packages other callers left
    // unsaved moves each time they edit or save, so the count says nothing of them.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package->GetName())) {
      if (McpCapabilityPrincipal::ActiveRequestPermitsPath(McpReplyJudge::AnswersTo(Package->GetName()))) {
        LeftDirty++;
        LeftDirtyPackages.Add(Package->GetName());
      }
      return;
    }
    if (OnlyPackages.Num() > 0 && !OnlyPackages.Contains(Package->GetName())) {
      LeftDirty++;
      LeftDirtyPackages.Add(Package->GetName());
      return;
    }
    TotalDirty++;

    FString PackagePath = Package->GetPathName();
    if (McpIsScratchPackage(Package)) {
      SkippedCount++;
      SkippedPackages.Add(PackagePath);
      Receipt.NoteSkipped(FString::Printf(TEXT("save:%s"), *PackagePath),
                          TEXT("transient or temporary package"));
      UE_LOG(LogEngineWireSubsystem, Verbose,
             TEXT("HandleControlEditorSaveAll: Skipping transient/temp package: %s"), *PackagePath);
      return;
    }
    // Engine content is never written (McpSafeAssetSave refuses it): a usage flag the engine sets on its own material
    // or mesh dirties it, and counting it as a failure failed every save_all for the rest of the session.
    if (McpSafeOperations::IsEngineContentPackage(Package->GetName())) {
      SkippedCount++;
      EngineSkipped++;
      SkippedPackages.Add(PackagePath);
      Receipt.NoteSkipped(FString::Printf(TEXT("save:%s"), *PackagePath), TEXT("engine content, which is never saved"));
      return;
    }

    const FString StepId = FString::Printf(TEXT("save:%s"), *PackagePath);

    UWorld* PackageWorld = UWorld::FindWorldInPackage(Package);
    if (PackageWorld) {
      if (PackageWorld->PersistentLevel && McpSafeLevelSave(PackageWorld->PersistentLevel, PackagePath)) {
        SavedWorldCount++;
        Receipt.NoteCompleted(StepId, TEXT("level package written to disk"));
      } else {
        bSuccess = false;
        FailedPackages.Add(PackagePath);
        Receipt.NoteNotCompleted(StepId, TEXT("level save failed; this package is unchanged on disk"));
        UE_LOG(LogEngineWireSubsystem, Warning,
               TEXT("HandleControlEditorSaveAll: Failed to save world package: %s"), *PackagePath);
      }
      return;
    }

    if (McpSafeAssetSave(Package)) {
      SavedContentCount++;
      Receipt.NoteCompleted(StepId, TEXT("content package written to disk"));
    } else {
      bSuccess = false;
      FailedPackages.Add(PackagePath);
      Receipt.NoteNotCompleted(StepId, TEXT("content save failed; this package is unchanged on disk"));
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("HandleControlEditorSaveAll: Failed to save content package: %s"), *PackagePath);
    }
  };

  for (UPackage* Package : DirtyWorldPackages) {
    ProcessPackage(Package);
  }

  for (UPackage* Package : DirtyContentPackages) {
    ProcessPackage(Package);
  }

  // A named package the editor holds but could not mark dirty (a material usage flag set while a mesh was still
  // loading) is written too: its file lacks what the editor shows.
  for (const FString& Name : OnlyPackages) {
    ProcessPackage(FindPackage(nullptr, *Name));
  }

  // The message gives every count; a reply also carried each of them as a field, and two empty lists, on every save.
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  if (SkippedPackages.Num() > 0) Resp->SetArrayField(TEXT("skippedPackages"), McpHandlerUtils::ToJsonStringArray(SkippedPackages));
  if (FailedPackages.Num() > 0) Resp->SetArrayField(TEXT("failedPackages"), McpHandlerUtils::ToJsonStringArray(FailedPackages));
  if (LeftDirtyPackages.Num() > 0) Resp->SetArrayField(TEXT("leftDirtyPackages"), McpHandlerUtils::ToJsonStringArray(LeftDirtyPackages));

  if (FailedPackages.Num() > 0) {
    Receipt.AddCompensatingCapability(TEXT("control_editor.save_all"));
    Receipt.SetCallerAction(FString::Printf(
        TEXT("%d package(s) are already written to disk and stay written. Resolve the listed "
             "failures (check out or clear the read-only flag on failedPackages) and call "
             "control_editor.save_all again to finish the remaining %d."),
        SavedWorldCount + SavedContentCount, FailedPackages.Num()));
  } else {
    Receipt.SetCallerAction(
        TEXT("Nothing outstanding. The saved packages are durable and are not undoable."));
  }
  Receipt.DescribeInto(Resp);

  // A path-restricted caller is told that what lies outside its paths was neither saved nor counted, in the same words
  // whatever lies there.
  const TCHAR* Outside = McpCapabilityPrincipal::ActiveRequestIsPathRestricted()
      ? TEXT("; packages outside this caller's paths are neither saved nor counted") : TEXT("");
  if (bSuccess || TotalDirty == 0) {
    SendAutomationResponse(Socket, RequestId, true,
                           FString::Printf(TEXT("Saved %d world and %d content packages (skipped %d transient/temp and %d "
                                                "engine content; left %d other dirty package(s) unsaved%s)"),
                                           SavedWorldCount, SavedContentCount, SkippedCount - EngineSkipped, EngineSkipped,
                                           LeftDirty, Outside),
                           Resp, FString());
  } else {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("SAVE_FAILED"),
                              FString::Printf(TEXT("Failed to save all packages. Saved %d of %d dirty packages."),
                                               SavedWorldCount + SavedContentCount,
                                               TotalDirty - SkippedCount),
                              Resp);
  }
  return true;
}
