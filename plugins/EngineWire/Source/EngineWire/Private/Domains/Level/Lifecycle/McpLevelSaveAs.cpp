#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Domains/Level/McpLevelActions.h"
#include "Domains/Level/Lifecycle/McpLevelPathSafety.h"

#include "Editor.h"
#include "Engine/World.h"
#include "RenderingThread.h"

#include "Safety/McpSafeOperationsLevelSave.h"
#include "Safety/McpSafeOperationsMapLoad.h"

namespace McpLevelHandlers {
bool HandleSaveLevelAsAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
    // Force cleanup to prevent potential deadlocks with HLODs/WorldPartition
    // during save
    FlushRenderingCommands();
    if (GEditor) {
      GEditor->ForceGarbageCollection(true);
    }
    FlushRenderingCommands();

    FString SavePath = GetJsonStringField(Payload, TEXT("savePath"));
    if (SavePath.IsEmpty()) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("savePath required for save_level_as"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    const FString LevelPathError = CheckLevelPathIsOpenLevel(Payload);
    if (!LevelPathError.IsEmpty()) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId, LevelPathError, TEXT("LEVEL_NOT_LOADED"));
      return true;
    }

    const FString SavePathAsGiven = SavePath;
    SavePath = SanitizeProjectRelativePath(SavePath);
    if (SavePath.IsEmpty()) {
      Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false,
                             McpPathRefusalMessage(TEXT("savePath"), SavePathAsGiven),
                             nullptr, TEXT("SECURITY_VIOLATION"));
      return true;
    }
    // McpSafeLevelSave never overwrites another package, but its refusal reached only the log and the reply
    // said "check Output Log for details". Name it here.
    // One name from here on: the package (/Game/Maps/Arena), as the map file and the reply name it, even when savePath
    // came as an object path (/Game/Maps/Arena.Arena).
    SavePath = FPackageName::ObjectPathToPackageName(SavePath);
    const FString& SavePackage = SavePath;
    if (FPackageName::DoesPackageExist(SavePackage) && !IsCurrentEditorWorldPackage(SavePackage)) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("Something already exists at %s, and save_as never overwrites it: pick another savePath."), *SavePackage),
          TEXT("ASSET_ALREADY_EXISTS"));
      return true;
    }

    // McpSafeLevelSave refuses a map file path past McpMaxMapFilePathLength too, but only into the log: said here.
    FString AbsoluteFilePath;
    const int32 MaxLength = McpSafeOperations::McpMaxMapFilePathLength;
    if (TryGetAbsoluteMapFilename(SavePath, AbsoluteFilePath) && AbsoluteFilePath.Len() > MaxLength)
    {
      TSharedPtr<FJsonObject> ErrorDetail = McpHandlerUtils::CreateResultObject();
      ErrorDetail->SetStringField(TEXT("attemptedPath"), SavePath);
      ErrorDetail->SetStringField(TEXT("absolutePath"), AbsoluteFilePath);
      ErrorDetail->SetNumberField(TEXT("pathLength"), AbsoluteFilePath.Len());
      ErrorDetail->SetNumberField(TEXT("maxLength"), MaxLength);
      Subsystem.SendAutomationResponse(
          RequestingSocket, RequestId, false,
          FString::Printf(TEXT("Path too long (%d chars, max %d): %s"), AbsoluteFilePath.Len(), MaxLength, *SavePath),
          ErrorDetail, TEXT("PATH_TOO_LONG"));
      return true;
    }

    bool bSaved = false;
    FString SaveFailure, From;
    if (UWorld *World = McpHandlerUtils::GetEditorWorld()) {
      if (McpSafeOperations::McpIsUnsavedWorldPartitionTemplate(World)) {
        Subsystem.SendAutomationError(RequestingSocket, RequestId,
                               TEXT("save_level_as cannot save an unsaved World Partition template level; create_level or load a level first"),
                               TEXT("UNSAVED_TEMPLATE_LEVEL"));
        return true;
      }
      // The new level is opened once it is saved, as the editor's own Save As does (SaveCurrentAs). Left open, the old one took what
      // was meant for the new: a session emptied it and saved it. What that would lose is asked first: a sublevel's changes, since
      // this level's go into the new file. One never saved becomes the new one in the save itself.
      if (!McpSafeOperations::McpIsUnsavedLevelPath(World->GetOutermost()->GetName()) && !IsCurrentEditorWorldPackage(SavePath)) {
        From = World->GetOutermost()->GetName();
        if (McpHandlerUtils::IsPlaySessionRunning()) { // loading a level ends a Play, whoever's it is
          Subsystem.SendAutomationError(RequestingSocket, RequestId,
              TEXT("Saved under another path the new level is opened, which waits until Play has ended: call again then, or send it with options.afterPlay true. Nothing was saved."),
              TEXT("PIE_ACTIVE"));
          return true;
        }
        TSharedPtr<FJsonObject> LossDetails;
        const FString Loss = McpSafeOperations::McpRefuseLoadOverUnsavedLevels(
            SavePath, TEXT("The new level is opened in place of this one, as after the editor's Save As: save them first (control_editor save_all). Nothing was saved."),
            LossDetails, false, World->GetOutermost());
        if (!Loss.IsEmpty()) {
          Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false, Loss, LossDetails, TEXT("DIRTY_PACKAGES"));
          return true;
        }
      }
      // Use McpSafeLevelSave to prevent Intel GPU driver crashes
      // Explicitly use 5 retries for Intel GPU resilience (max 7.75s total retry time)
      bSaved = McpSafeOperations::McpSafeLevelSave(World->PersistentLevel, SavePath, 5, &SaveFailure);
    }
    if (bSaved) {
      // The registry hears of the saved level at once, so rename and duplicate find it.
      if (!AbsoluteFilePath.IsEmpty()) {
        ScanLevelPackagePath(SavePath, AbsoluteFilePath);
      }

      TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
      // savedAssetPath gives the receipt the new level's handle and change, as save answers it.
      Resp->SetStringField(TEXT("savedAssetPath"), SavePath);
      Resp->SetBoolField(TEXT("saved"), true);
      const FString Said = FString::Printf(TEXT("Level saved as %s"), *SavePath);
      if (From.IsEmpty()) {
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true, Said, Resp, FString());
        return true;
      }
      const FEditorViewportClient* View = GetActiveEditorViewportClientForMcp();
      const bool bWasGameView = View && View->IsInGameView();
      if (McpSafeOperations::McpSafeLoadMap(SavePath)) {
        McpReplyWhenLevelSettles(TWeakObjectPtr<UEngineWireSubsystem>(&Subsystem), RequestingSocket, RequestId,
            Said + FString::Printf(TEXT(", which is the open level now; %s is as it was last saved"), *From), Resp, bWasGameView);
        return true;
      }
      const UWorld* Open = McpHandlerUtils::GetEditorWorld();
      Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false,
          Said + FString::Printf(TEXT(", but it could not be opened (open now: %s)"), Open ? *Open->GetOutermost()->GetName() : TEXT("no level")),
          Resp, TEXT("LOAD_FAILED"));
    } else {
      // A failed save is answered (it used to send nothing, so the caller hung)
      TSharedPtr<FJsonObject> ErrorDetail = McpHandlerUtils::CreateResultObject();
      ErrorDetail->SetStringField(TEXT("attemptedPath"), SavePath);
      // The engine's own refusal, so the caller can act on it; "check Output Log for details" told it nothing.
      const FString Reason = SaveFailure.IsEmpty() ? FString(TEXT("the engine logged no reason")) : SaveFailure;
      ErrorDetail->SetStringField(TEXT("reason"), Reason);
      Subsystem.SendAutomationResponse(
          RequestingSocket, RequestId, false,
          FString::Printf(TEXT("Failed to save level as %s: %s"), *SavePath, *Reason),
          ErrorDetail, TEXT("SAVE_FAILED"));
    }
    return true;
}
} // namespace McpLevelHandlers
