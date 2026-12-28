#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpScreenshotResample.h"

// inspect get_editor_state: each of its five reads below (project, editor and world settings, viewport,
// selection) carries the count of shader jobs still compiling, since the viewport and any picture of it show
// the engine default material for what they cover until it reads 0.
namespace McpInspectHandlers {

bool HandleInspectSettingsAction(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    const FString &SubAction, const FString &LowerSubAction,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    TSharedPtr<FJsonObject> Resp)
{
        // Only the project's settings are read without an editor: the rest read the editor's own state.
        if (!GEditor && !LowerSubAction.Equals(TEXT("get_project_settings")))
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("%s reads the editor, and none is running."), *SubAction), TEXT("NO_EDITOR"));
            return true;
        }
        if (LowerSubAction.Equals(TEXT("get_project_settings")))
        {
            Resp->SetStringField(TEXT("projectName"), FApp::GetProjectName());
            Resp->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
            Resp->SetStringField(TEXT("buildConfig"), LexToString(FApp::GetBuildConfiguration()));
            Resp->SetStringField(TEXT("projectDir"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
            if (const UGeneralProjectSettings* ProjectSettings = GetDefault<UGeneralProjectSettings>())
            {
                Resp->SetStringField(TEXT("description"), ProjectSettings->Description);
                Resp->SetStringField(TEXT("homepage"), ProjectSettings->Homepage);
                Resp->SetStringField(TEXT("supportContact"), ProjectSettings->SupportContact);
                Resp->SetStringField(TEXT("projectVersion"), ProjectSettings->ProjectVersion);
                Resp->SetStringField(TEXT("companyName"), ProjectSettings->CompanyName);
                Resp->SetStringField(TEXT("copyrightNotice"), ProjectSettings->CopyrightNotice);
                Resp->SetStringField(TEXT("projectID"), ProjectSettings->ProjectID.ToString());
                Resp->SetBoolField(TEXT("startInVR"), ProjectSettings->bStartInVR);
            }
            McpAddShaderCompileState(Resp, nullptr);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                   TEXT("Project settings retrieved"), Resp, FString());
            return true;
        }
        else if (LowerSubAction.Equals(TEXT("get_editor_settings")))
        {
            if (const ULevelEditorViewportSettings* ViewportSettings = GetDefault<ULevelEditorViewportSettings>())
            {
                Resp->SetNumberField(TEXT("mouseSensitivity"), ViewportSettings->MouseSensitivty);
                Resp->SetNumberField(TEXT("mouseScrollCameraSpeed"), ViewportSettings->MouseScrollCameraSpeed);
                Resp->SetBoolField(TEXT("useDistanceScaledCamera"), ViewportSettings->bUseDistanceScaledCameraSpeed);
            }
            Resp->SetBoolField(TEXT("isSimulating"), GEditor->bIsSimulatingInEditor);
            Resp->SetBoolField(TEXT("isPIEActive"), McpHandlerUtils::IsPlaySessionRunning());
            Resp->SetNumberField(TEXT("gameAgnosticSavedFPS"), GEngine ? GEngine->GetMaxFPS() : 0.0);
            Resp->SetBoolField(TEXT("isEditor"), GIsEditor);
            Resp->SetNumberField(TEXT("gRunningCommandlet"), IsRunningCommandlet() ? 1 : 0);
            McpAddShaderCompileState(Resp, nullptr);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                   TEXT("Editor settings retrieved"), Resp, FString());
            return true;
        }
        else if (LowerSubAction.Equals(TEXT("get_world_settings")))
        {
            UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();

            if (World)
            {
                Resp->SetStringField(TEXT("worldName"), World->GetName());
                if (ULevel* CurrentLevel = World->GetCurrentLevel())
                {
                    Resp->SetStringField(TEXT("levelName"), CurrentLevel->GetName());
                }
                Resp->SetStringField(TEXT("packageName"), World->GetOutermost()->GetName());
                Resp->SetNumberField(TEXT("timeSeconds"), World->GetTimeSeconds());
                Resp->SetNumberField(TEXT("realTimeSeconds"), World->GetRealTimeSeconds());
                Resp->SetNumberField(TEXT("deltaTimeSeconds"), World->GetDeltaSeconds());
                Resp->SetBoolField(TEXT("hasBegunPlay"), World->HasBegunPlay());
                Resp->SetBoolField(TEXT("isPlayInEditor"), World->IsPlayInEditor());
                if (World->IsPlayInEditor()) Resp->SetStringField(TEXT("play"), McpPlaySession::WhosePlay());
                Resp->SetBoolField(TEXT("isPaused"), World->IsPaused());
                if (AWorldSettings* WorldSettings = World->GetWorldSettings())
                {
                    Resp->SetNumberField(TEXT("killZ"), WorldSettings->KillZ);
                    Resp->SetNumberField(TEXT("worldGravityZ"), WorldSettings->GetGravityZ());
                    Resp->SetNumberField(TEXT("timeDilation"), WorldSettings->TimeDilation);
                    Resp->SetBoolField(TEXT("enableWorldBoundsChecks"), WorldSettings->bEnableWorldBoundsChecks);
                    if (UClass* GameModeClass = WorldSettings->DefaultGameMode.Get())
                    {
                        Resp->SetStringField(TEXT("defaultGameMode"), GameModeClass->GetPathName());
                    }
                }
                // Level summary (levelPath, streamingLevels, worldSettings,
                // lightingBuilt...) shared with get_level_details.
                McpAppendLevelDetails(World, Resp);
                McpAddShaderCompileState(Resp, nullptr);
                Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                       TEXT("World settings retrieved"), Resp, FString());
            }
            else
            {
                Bridge.SendAutomationError(RequestingSocket, RequestId,
                                    TEXT("No world available"),
                                    TEXT("WORLD_NOT_FOUND"));
            }
            return true;
        }
        else if (LowerSubAction.Equals(TEXT("get_viewport_info")))
        {
            // Size, the level viewport camera/view mode/realtime flag, world
            // type and (in PIE) the view target + camera manager — see
            // McpInspectViewport.cpp.
            McpAppendViewportInfo(Resp);
            McpAddShaderCompileState(Resp, nullptr);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                   TEXT("Viewport info retrieved"), Resp, FString());
            return true;
        }
        else if (LowerSubAction.Equals(TEXT("get_selected_actors")))
        {
            TArray<TSharedPtr<FJsonValue>> ActorsArray;
            const TArray<AActor*> SelectedActors = McpHandlerUtils::GetSelectedActors();
            for (AActor* Actor : SelectedActors)
            {
                if (Actor && McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
                {
                    TSharedPtr<FJsonObject> ActorObj = McpHandlerUtils::CreateResultObject();
                    ActorObj->SetStringField(TEXT("name"), Actor->GetName());
                    ActorObj->SetStringField(TEXT("path"), Actor->GetPathName());
                    ActorObj->SetStringField(TEXT("class"), Actor->GetClass()->GetName());
                    ActorsArray.Add(MakeShared<FJsonValueObject>(ActorObj));
                }
            }
            Resp->SetArrayField(TEXT("actors"), ActorsArray);
            Resp->SetNumberField(TEXT("count"), ActorsArray.Num());
            McpAddShaderCompileState(Resp, nullptr);
            Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                   TEXT("Selected actors retrieved"), Resp, FString());
            return true;
        }
        // get_scene_stats / get_performance_stats / get_memory_stats live in
        // McpInspectStats.cpp (split for the
        // 250-pure-line ceiling). Delegate to it; it returns false for anything
        // it does not own, which reaches this function's final return false.
        return HandleInspectStatsAction(Bridge, RequestId, LowerSubAction,
                                        RequestingSocket, Resp);
}

} // namespace McpInspectHandlers
