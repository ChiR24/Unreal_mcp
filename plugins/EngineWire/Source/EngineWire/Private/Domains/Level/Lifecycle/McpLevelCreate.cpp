#include "Domains/Level/McpLevelActions.h"
#include "Domains/Level/Lifecycle/McpLevelDirtyPackageLoad.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Safety/McpSafeOperationsMapLoad.h"

namespace McpLevelHandlers {
bool HandleCreateNewLevelAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
    FString LevelName = McpGetFirstStringField(Payload, {TEXT("levelName")});

    // SECURITY: Sanitize LevelName to prevent path injection
    // Remove any path separators (only allow the final name component)
    // and reject traversal sequences
    if (!LevelName.IsEmpty()) {
      int32 LastSlash = -1;
      LevelName.FindLastChar(TEXT('/'), LastSlash);
      if (LastSlash >= 0) {
        LevelName = LevelName.RightChop(LastSlash + 1);
      }
      LevelName.FindLastChar(TEXT('\\'), LastSlash);
      if (LastSlash >= 0) {
        LevelName = LevelName.RightChop(LastSlash + 1);
      }
      if (LevelName.Contains(TEXT(".."))) {
        Subsystem.SendAutomationResponse(
            RequestingSocket, RequestId, false,
            TEXT("Invalid levelName: contains path traversal (..)"),
            nullptr, TEXT("SECURITY_VIOLATION"));
        return true;
      }
    }

    // savePath is the published alias: create_level declared it but read only
    // levelPath, so a savePath call quietly landed in /Game/Maps.
    const FString LevelPath = McpGetFirstStringField(Payload, {TEXT("levelPath"), TEXT("savePath")});

    // Parse useWorldPartition - default to false for faster level creation
    // World Partition levels take 20+ seconds to unload in UE 5.7
    const bool bUseWorldPartition = GetJsonBoolField(Payload, TEXT("useWorldPartition"), false);

    // SECURITY: Sanitize LevelPath to prevent path traversal attacks
    // Rejects paths containing "..", double slashes, or invalid characters
    // that could cause engine crashes or security violations
    FString SanitizedLevelPath = SanitizeProjectRelativePath(LevelPath);
    if (!LevelPath.IsEmpty() && SanitizedLevelPath.IsEmpty()) {
      Subsystem.SendAutomationResponse(
          RequestingSocket, RequestId, false,
          McpPathRefusalMessage(TEXT("levelPath"), LevelPath),
          nullptr, TEXT("SECURITY_VIOLATION"));
      return true;
    }

    // levelPath is the level's folder and levelName its name; levelPath alone is the full path, levelName alone a level
    // under /Game/Maps.
    FString SavePath;

    if (!SanitizedLevelPath.IsEmpty() && !LevelName.IsEmpty() &&
        FPaths::GetBaseFilename(SanitizedLevelPath).Equals(LevelName, ESearchCase::IgnoreCase)) {
      // The folder already ends in the level name: it is the full path.
      SavePath = SanitizedLevelPath;
    } else if (!SanitizedLevelPath.IsEmpty() && !LevelName.IsEmpty()) {
      SavePath = SanitizedLevelPath / LevelName;
    } else if (!LevelName.IsEmpty()) {
      SavePath = FString::Printf(TEXT("/Game/Maps/%s"), *LevelName);
    } else if (!SanitizedLevelPath.IsEmpty()) {
      SavePath = SanitizedLevelPath;
    }

    if (SavePath.IsEmpty()) {
      Subsystem.SendAutomationError(
          RequestingSocket, RequestId,
          TEXT("levelName or levelPath required for create_level"),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }

    // create_level ends by loading the level, which replaces the open one:
    // saveDirtyPackages saves unsaved work first, discardUnsaved drops it (as load does); with both, what can be saved is
    // saved and the rest (an untitled level, which has no file to save to) is dropped.
    const bool bSaveDirtyPackages = GetJsonBoolField(Payload, TEXT("saveDirtyPackages"), false);
    const bool bDiscardUnsaved = GetJsonBoolField(Payload, TEXT("discardUnsaved"), false);
    if (bSaveDirtyPackages) {
      int32 WorldBefore = 0, ContentBefore = 0, WorldAfter = 0, ContentAfter = 0, Failed = 0;
      TArray<FString> FailedNames;
      if (!SaveBlockingDirtyPackagesForLevelLoad(WorldBefore, ContentBefore, WorldAfter, ContentAfter, Failed, &FailedNames)) {
        const TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
        const TArray<UPackage*> Left = AddBlockingDirtyPackages(Details);
        TArray<TSharedPtr<FJsonValue>> FailedValues;
        for (const FString &Name : FailedNames)
          FailedValues.Add(MakeShared<FJsonValueString>(Name));
        Details->SetArrayField(TEXT("failedPackages"), FailedValues);
        const FString First = FailedNames.Num() > 0 ? FailedNames[0] : FirstPackageName(Left);
        Subsystem.SendAutomationResponse(
            RequestingSocket, RequestId, false,
            FString::Printf(TEXT("saveDirtyPackages: %d package(s) failed to save and %d remain dirty, %s first; nothing was created. Save them elsewhere (an unsaved template level under /Temp needs manage_level save_level_as) or pass discardUnsaved true to drop them"),
                            Failed, WorldAfter + ContentAfter, *First),
            Details, TEXT("DIRTY_PACKAGES"));
        return true;
      }
    }
    // Both branches below end in a load; refused here, nothing is created.
    TSharedPtr<FJsonObject> LossDetails;
    const FString Loss = bDiscardUnsaved ? FString() : McpSafeOperations::McpRefuseLoadOverUnsavedLevels(
        SavePath, TEXT("Pass saveDirtyPackages true to save them first, discardUnsaved true to drop them, or save them with manage_level save."), LossDetails);
    if (!Loss.IsEmpty()) {
      Subsystem.SendAutomationResponse(RequestingSocket, RequestId, false, Loss, LossDetails, TEXT("DIRTY_PACKAGES"));
      return true;
    }

    // Check if map already exists
    if (FPackageName::DoesPackageExist(SavePath)) {
      TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
      Resp->SetStringField(TEXT("levelPath"), SavePath);
      Resp->SetStringField(TEXT("packagePath"), SavePath);
      Resp->SetBoolField(TEXT("alreadyExists"), true);
      const bool bLoaded = McpSafeOperations::McpSafeLoadMap(SavePath, true);
      Resp->SetBoolField(TEXT("loaded"), bLoaded);
      UWorld* LoadedWorld = McpHandlerUtils::GetEditorWorld();
      if (bLoaded && LoadedWorld) {
        Resp->SetStringField(TEXT("currentLevelPath"), LoadedWorld->GetOutermost()->GetName());
      }
      Subsystem.SendAutomationResponse(
          RequestingSocket, RequestId, bLoaded,
          bLoaded ? FString::Printf(TEXT("Level already exists and was loaded: %s"), *SavePath)
                  : FString::Printf(TEXT("Level already exists but could not be loaded: %s"), *SavePath),
          Resp, bLoaded ? FString() : TEXT("LOAD_FAILED"));
      return true;
    }

    // UE 5.7: GEditor->NewMap can assert while destroying the current editor
    // world if TickTaskManager still tracks a level from a previous automation
    // map transition. The manage_level_structure create_level path creates and
    // saves an inactive UWorld package without switching the editor world, so it
    // avoids EditorDestroyWorld/NewMap entirely while still producing a real
    // level asset that manage_level load/stream/export actions can use.
    TSharedPtr<FJsonObject> CreatePayload = MakeShared<FJsonObject>();
    CreatePayload->SetStringField(TEXT("subAction"), TEXT("create_level"));
    CreatePayload->SetStringField(TEXT("levelName"), FPaths::GetBaseFilename(SavePath));
    CreatePayload->SetStringField(TEXT("levelPath"), FPaths::GetPath(SavePath));
    CreatePayload->SetBoolField(TEXT("bCreateWorldPartition"), bUseWorldPartition);
    CreatePayload->SetBoolField(TEXT("save"), true);
    CreatePayload->SetBoolField(TEXT("loadAfterCreate"), true);
    CreatePayload->SetBoolField(TEXT("discardUnsaved"), bDiscardUnsaved);
    return FMcpLevelHandlerAccess::ManageLevelStructure(
        Subsystem, RequestId, TEXT("manage_level_structure"), CreatePayload,
        RequestingSocket);
}
} // namespace McpLevelHandlers
