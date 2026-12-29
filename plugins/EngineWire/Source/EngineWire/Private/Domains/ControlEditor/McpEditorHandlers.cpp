#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/ConsoleCommand/McpConsoleNamedSetting.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"
#include "Domains/ControlEditor/EditorUi/McpEditorUi.h"
#include "Domains/ControlEditor/Selection/McpEditorSelection.h"
#include "Domains/ControlEditor/Toolsets/McpEditorToolsets.h"
#include "Domains/ControlEditor/Viewport/McpEditorShowFlags.h"
#include "Domains/Level/McpLevelActions.h"
#include "Domains/Play/McpExplore.h"
#include "Domains/Play/McpFuzz.h"
#include "Domains/Play/McpPlaytest.h"
#include "Domains/Play/Through/McpPlayThrough.h"
#include "Domains/Play/Trail/McpPlayTrail.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Foundation/Viewport/McpPictureQuality.h"
#include "Foundation/Viewport/McpViewPin.h"

bool UEngineWireSubsystem::HandleControlEditorAction(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  if (!Payload.IsValid()) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("control_editor payload missing."),
                        TEXT("INVALID_PAYLOAD"));
    return true;
  }

  const FString LowerSub = McpConsolidatedActions::GetPayloadSubAction(Payload);

  if (LowerSub == TEXT("play"))
    return HandleControlEditorPlay(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("stop") || LowerSub == TEXT("stop_pie"))
    return HandleControlEditorStop(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("playtest"))
    return McpPlaytest::Handle(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("run_play_tests"))
    return McpPlayTests::HandleRun(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("list_play_tests"))
    return McpPlayTests::HandleList(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("delete_play_test"))
    return McpPlayTests::HandleDelete(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("explore_level"))
    return McpExplore::Handle(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("play_through"))
    return McpPlayThrough::Handle(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("get_last_play"))
    return McpPlayTrail::Handle(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("fuzz_blueprint"))
    return McpFuzz::Handle(*this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("eject"))
    return HandleControlEditorEject(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("possess"))
    return HandleControlEditorPossess(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_view_target") ||
      LowerSub == TEXT("set_game_view_target"))
    return HandleControlEditorSetViewTarget(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("focus_actor"))
    return HandleControlEditorFocusActor(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_selected_actors"))
    return McpEditorSelection::Handle(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_camera") ||
      LowerSub == TEXT("set_camera_position") ||
      LowerSub == TEXT("set_viewport_camera"))
    return HandleControlEditorSetCamera(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_view_mode"))
    return HandleControlEditorSetViewMode(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_camera_fov"))
    return HandleControlEditorSetCameraFov(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_game_speed"))
    return HandleControlEditorSetGameSpeed(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("open_asset"))
    return HandleControlEditorOpenAsset(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("screenshot") || LowerSub == TEXT("take_screenshot")) {
    // Given back as the reply goes out, however many frames later (SendAutomationResponse).
    if (const FString Why = McpPictureQuality::Take(RequestId, Payload); !Why.IsEmpty()) {
      SendAutomationError(RequestingSocket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
      return true;
    }
    McpViewBefore::Take(RequestId, Payload);
    return HandleControlEditorScreenshot(RequestId, Payload, RequestingSocket);
  }
  if (LowerSub == TEXT("pause"))
    return HandleControlEditorPause(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("resume"))
    return HandleControlEditorResume(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("open_editor_tab"))
    return HandleOpenEditorTab(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("close_tab"))
    return HandleCloseEditorTabForMcp(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("describe_reflected_api"))
    return HandleDescribeReflectedApi(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("invoke_reflected_function"))
    return HandleInvokeReflectedFunction(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("list_editor_toolsets"))
    return McpEditorToolsets::HandleListToolsets(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("epic_mcp_status"))
    return McpEditorToolsets::HandleEpicMcpStatus(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("call_editor_tool") || LowerSub == TEXT("call_editor_tool_destructive"))
    return McpEditorToolsets::HandleCallTool(this, RequestId, Payload, RequestingSocket,
                                             LowerSub == TEXT("call_editor_tool_destructive"));
  if (LowerSub == TEXT("console_command") || LowerSub == TEXT("execute_command"))
    return HandleConsoleCommandAction(RequestId, TEXT("console_command"), Payload, RequestingSocket);
  if (LowerSub == TEXT("step_frame"))
    return HandleControlEditorStepFrame(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("start_recording"))
    return HandleControlEditorStartRecording(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("stop_recording"))
    return HandleControlEditorStopRecording(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("start_video_capture") || LowerSub == TEXT("stop_video_capture") ||
      LowerSub == TEXT("video_capture_status"))
    return HandleVideoCaptureForMcp(this, LowerSub, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("create_bookmark"))
    return HandleControlEditorCreateBookmark(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("jump_to_bookmark"))
    return HandleControlEditorJumpToBookmark(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_preferences"))
    return HandleControlEditorSetPreferences(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("restore_editor_window"))
    return HandleControlEditorRestoreWindow(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_viewport_realtime"))
    return HandleControlEditorSetViewportRealtime(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("read_editor_ui"))
    return McpEditorUi::HandleRead(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("simulate_input"))
    return HandleControlEditorSimulateInput(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("close_asset"))
    return HandleControlEditorCloseAsset(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("save_all"))
    return HandleControlEditorSaveAll(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("restart_editor"))
    return HandleControlEditorRestart(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("undo"))
    return HandleControlEditorUndo(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("redo"))
    return HandleControlEditorRedo(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("restore_point"))
    return McpEditorCheckpoint::Handle(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_editor_mode"))
    return HandleControlEditorSetEditorMode(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("show_stats"))
    return HandleControlEditorShowStats(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("hide_stats"))
    return HandleControlEditorHideStats(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_game_view"))
    return HandleControlEditorSetGameView(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_immersive_mode"))
    return HandleControlEditorSetImmersiveMode(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_show_flags"))
    return McpEditorShowFlags::Handle(this, RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("single_frame_step"))
    return HandleControlEditorStepFrame(RequestId, Payload, RequestingSocket);
  if (LowerSub == TEXT("set_fixed_delta_time"))
    return HandleControlEditorSetFixedDeltaTime(RequestId, Payload, RequestingSocket);
  // manage_level load under the editor's name, one implementation and its replies, for a level under /Game or /Engine
  // only, as open_level always opened (a /Script path or a plugin's level is SECURITY_VIOLATION); never streamed in.
  if (LowerSub == TEXT("open_level")) {
    const FString Requested = GetJsonStringField(Payload, TEXT("levelPath"));
    const FString Resolved = McpLevelHandlers::ResolveLoadLevelPath(Requested, false);
    if (!Resolved.IsEmpty() && !Resolved.StartsWith(TEXT("/Game/")) && !Resolved.StartsWith(TEXT("/Engine/"))) {
      SendStandardErrorResponse(this, RequestingSocket, RequestId, TEXT("SECURITY_VIOLATION"),
                                FString::Printf(TEXT("Invalid levelPath '%s': only a level under /Game or /Engine can be used here."), *Requested),
                                nullptr);
      return true;
    }
    const TSharedPtr<FJsonObject> Load = MakeShared<FJsonObject>(*Payload);
    Load->RemoveField(TEXT("streaming"));
    return McpLevelHandlers::HandleLoadLevelAction(*this, RequestId, Load, RequestingSocket);
  }
  if (LowerSub == TEXT("set_viewport_resolution")) {
    // The action arrives here as set_viewport_resolution, and this builds the
    // console_command call with r.SetRes that the record's routing names.
    double Width = 0.0;
    double Height = 0.0;
    if (!Payload->TryGetNumberField(TEXT("width"), Width) ||
        !Payload->TryGetNumberField(TEXT("height"), Height) || Width <= 0.0 ||
        Height <= 0.0) {
      SendStandardErrorResponse(this, RequestingSocket, RequestId,
                                TEXT("VALIDATION_ERROR"),
                                TEXT("Width and height must be positive numbers"),
                                nullptr);
      return true;
    }
    TSharedPtr<FJsonObject> ConsolePayload = MakeShared<FJsonObject>();
    ConsolePayload->Values = Payload->Values;
    const FString Command = FString::Printf(TEXT("r.SetRes %dx%d"), static_cast<int32>(Width), static_cast<int32>(Height));
    ConsolePayload->SetStringField(TEXT("command"), Command);
    // The variable is this action's own, so a caller held to paths may set it (McpConsoleNamedSetting.h).
    const FMcpConsoleNamedSetting Named(Command);
    return HandleConsoleCommandAction(RequestId, TEXT("console_command"), ConsolePayload,
                                      RequestingSocket);
  }

  SendStandardErrorResponse(
      this, RequestingSocket, RequestId, TEXT("UNKNOWN_ACTION"),
      FString::Printf(TEXT("Unknown editor control action: %s"), *LowerSub), nullptr);
  return true;
}
