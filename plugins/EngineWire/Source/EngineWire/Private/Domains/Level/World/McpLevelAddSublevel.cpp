#include "Domains/Level/McpLevelActions.h"
#include "Domains/Level/Lifecycle/McpLevelPathSafety.h"

#include "Editor.h"
#include "EditorLevelUtils.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpLevelHandlers {
static ULevelStreaming* ExistingSublevel(UWorld& World, const FString& Package)
{
    for (ULevelStreaming* Entry : World.GetStreamingLevels())
        if (Entry && Entry->GetWorldAssetPackageName().Equals(Package, ESearchCase::IgnoreCase)) return Entry;
    return nullptr;
}

bool HandleAddSublevelAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
    FString SubLevelPath = McpGetFirstStringField(Payload, {TEXT("subLevelPath"), TEXT("levelPath")});

    if (SubLevelPath.IsEmpty()) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId,
                          TEXT("subLevelPath required"),
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }

    const FString SubLevelPathAsGiven = SubLevelPath;
    // An object path (/Game/Maps/Sub.Sub) or a .umap name reads as its package: it was refused as a missing file.
    SubLevelPath = FPackageName::ObjectPathToPackageName(SanitizeProjectRelativePath(SubLevelPath));
    if (SubLevelPath.IsEmpty()) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId,
                          McpPathRefusalMessage(TEXT("subLevelPath"), SubLevelPathAsGiven),
                          TEXT("SECURITY_VIOLATION"));
      return true;
    }

    // Any other method used to become Blueprint while the reply echoed what was asked.
    FString StreamingMethod = TEXT("Blueprint");
    Payload->TryGetStringField(TEXT("streamingMethod"), StreamingMethod);
    const bool bAlwaysLoaded = StreamingMethod.Equals(TEXT("AlwaysLoaded"), ESearchCase::IgnoreCase);
    if (!bAlwaysLoaded && !StreamingMethod.Equals(TEXT("Blueprint"), ESearchCase::IgnoreCase)) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId,
          FString::Printf(TEXT("streamingMethod %s is not one of Blueprint (streamed in and out by the game) or AlwaysLoaded"), *StreamingMethod),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    StreamingMethod = bAlwaysLoaded ? TEXT("AlwaysLoaded") : TEXT("Blueprint");

    // Garbage is collected before the sublevel is added.
    if (GEditor) {
      GEditor->ForceGarbageCollection(true);
    }

    // Verify file existence (more robust than DoesPackageExist for new files)
    FString Filename;
    bool bFileFound = false;
    if (FPackageName::TryConvertLongPackageNameToFilename(
            SubLevelPath, Filename, FPackageName::GetMapPackageExtension())) {
      if (IFileManager::Get().FileExists(
              *FPaths::ConvertRelativePathToFull(Filename))) {
        bFileFound = true;
      }
    }


    if (!bFileFound) {
      // Try checking DoesPackageExist as last resort
      if (!FPackageName::DoesPackageExist(SubLevelPath)) {
        Subsystem.SendAutomationError(
            RequestingSocket, RequestId,
            FString::Printf(TEXT("Level file not found: %s"), *SubLevelPath),
            TEXT("PACKAGE_NOT_FOUND"));
        return true;
      }
    }

    UWorld *World = McpHandlerUtils::GetEditorWorld();
    if (!World) {
      Subsystem.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("No world loaded"),
                             TEXT("NO_WORLD"));
      return true;
    }
    // Where new actors are spawned after the call: adding a sublevel keeps it (see below).
    const auto CurrentLevelPath = [World]() {
      const ULevel* Current = World->GetCurrentLevel();
      return Current ? Current->GetOutermost()->GetName() : FString();
    };

    // A sub-level can only be added to the persistent level open in the
    // editor. parentLevel names that parent; a different one is refused rather
    // than silently adding the sub-level to whatever happens to be loaded.
    FString ParentLevel;
    Payload->TryGetStringField(TEXT("parentLevel"), ParentLevel);
    ParentLevel = FPackageName::ObjectPathToPackageName(ParentLevel);
    const FString OpenLevel = World->GetOutermost()->GetName();
    if (!ParentLevel.IsEmpty() && !ParentLevel.Equals(OpenLevel, ESearchCase::IgnoreCase)) {
      Subsystem.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("parentLevel %s is not the level open in the editor (%s); load it with manage_level load first, then add the sub-level"),
                          *ParentLevel, *OpenLevel),
          TEXT("PARENT_LEVEL_NOT_LOADED"));
      return true;
    }

    // Check if the sublevel is already in the world BEFORE trying to add it
    // This prevents "A level with that name already exists in the world" modal dialog
    // which blocks execution and causes test timeouts
    // An unloaded entry still owns its transform and streaming configuration.
    if (ULevelStreaming* ExistingStreamingLevel = ExistingSublevel(*World, SubLevelPath)) {
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("subLevelPath"), SubLevelPath);
        Result->SetStringField(TEXT("world"), World->GetName());
        Result->SetStringField(TEXT("streamingMethod"),
            ExistingStreamingLevel->IsA<ULevelStreamingAlwaysLoaded>() ? TEXT("AlwaysLoaded") : TEXT("Blueprint"));
        Result->SetBoolField(TEXT("alreadyExists"), true);
        Result->SetStringField(TEXT("currentLevel"), CurrentLevelPath());
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true,
                               FString::Printf(TEXT("Sublevel already in world: %s"), *SubLevelPath), Result);
        return true;
    }

    UClass *StreamingClass = bAlwaysLoaded ? ULevelStreamingAlwaysLoaded::StaticClass()
                                           : ULevelStreamingDynamic::StaticClass();

    // AddLevelToWorld makes the level it adds the current one, as the Levels panel's Add does, so spawns meant for the
    // open level landed in the sublevel without a word: the level that was current stays current (set_current_level
    // makes the sublevel current).
    ULevel* const CurrentBefore = World->GetCurrentLevel();
    ULevelStreaming *NewLevel = UEditorLevelUtils::AddLevelToWorld(
        World, *SubLevelPath, StreamingClass);
    if (CurrentBefore && World->SetCurrentLevel(CurrentBefore)) {
      FEditorDelegates::NewCurrentLevel.Broadcast();
    }
    if (NewLevel) {
      // AddLevelToWorld loads the level before it returns (RefreshStreamingLevels), so a null level here is a
      // file that did not load; the sleep that used to sit here only held the game thread for 100 ms.
      ULevel* LoadedLevel = NewLevel->GetLoadedLevel();
      bool bIsPendingLoad = NewLevel->IsStreamingStatePending();

      // If level is loaded or pending, it's a valid streaming level
      if (LoadedLevel || bIsPendingLoad) {
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("subLevelPath"), SubLevelPath);
        Result->SetStringField(TEXT("world"), World->GetName());
        Result->SetStringField(TEXT("streamingMethod"), StreamingMethod);
        Result->SetStringField(TEXT("currentLevel"), CurrentLevelPath());
        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true,
            FString::Printf(TEXT("Sublevel added; %s is still the current level, where new actors are spawned "
                                 "(set_current_level makes the sublevel current)."), *CurrentLevelPath()),
            Result);
      } else {
        // The level file did not load: take back the entry AddLevelToWorld made, so a refused call leaves
        // no broken sublevel in the open level.
        World->RemoveStreamingLevel(NewLevel);
        Subsystem.SendAutomationError(
            RequestingSocket, RequestId,
            FString::Printf(TEXT("Sublevel file not found: %s"), *SubLevelPath),
            TEXT("FILE_NOT_FOUND"));
      }
    } else {
      Subsystem.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("Failed to add sublevel %s (Check logs)"),
                          *SubLevelPath),
          TEXT("ADD_FAILED"));
    }
    return true;
}
} // namespace McpLevelHandlers

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveUnloadedStreamingEntry, "EngineWire.Preservation.UnloadedStreamingEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveUnloadedStreamingEntry::RunTest(const FString&)
{
    FPreviewScene Scene;
    auto* World = Scene.GetWorld();
    ULevelStreamingDynamic* Entry = NewObject<ULevelStreamingDynamic>(World, NAME_None, RF_Transient);
    const FString Path = TEXT("/Game/Maps/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Entry->SetWorldAssetByPackageName(FName(*Path));
    Entry->LevelTransform = FTransform(FVector(4, 5, 6));
    Entry->SetShouldBeLoaded(false);
    World->AddStreamingLevel(Entry);
    TestTrue(TEXT("unloaded membership retained"), !Entry->GetLoadedLevel() && McpLevelHandlers::ExistingSublevel(*World, Path) == Entry);
    TestTrue(TEXT("retained authored transform"), Entry->LevelTransform.GetLocation() == FVector(4, 5, 6));
    World->RemoveStreamingLevel(Entry);
    return true;
}
#endif
