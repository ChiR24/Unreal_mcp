#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Dom/JsonObject.h"
#include "GameFramework/Actor.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "Camera/PlayerCameraManager.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "IAssetViewport.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

#include "FileHelpers.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "LevelEditorSubsystem.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "LevelEditor.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Editor/Transactor.h"
#include "Safety/McpSafeOperationsEnumUndo.h"
#if MCP_HAS_INPUT_DEVICE_MAPPER
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#define MCP_CONTROL_HAS_INPUT_DEVICE_ID 1
#else
#define MCP_CONTROL_HAS_INPUT_DEVICE_ID 0
#endif
#if MCP_HAS_INPUT_KEY_EVENT_ARGS_SIMULATED
#define MCP_CONTROL_HAS_SIMULATED_INPUT_EVENT_ARGS 1
#else
#define MCP_CONTROL_HAS_SIMULATED_INPUT_EVENT_ARGS 0
#endif

bool IsSafeConsoleArgumentToken(const FString &Value);
FString MakeSafeConsoleName(const FString &RawName, const TCHAR *Prefix);
// Sends a level-load reply once the level has settled (some frames, texture streaming quiet, a few seconds at most),
// with settledSeconds; bRestoreGameView puts back the game view the load switched off.
void McpReplyWhenLevelSettles(TWeakObjectPtr<UEngineWireSubsystem> WeakThis, TSharedPtr<FMcpBridgeWebSocket> Socket,
                              const FString &RequestId, const FString &Message, TSharedPtr<FJsonObject> Resp,
                              bool bRestoreGameView);
FString NormalizeSimulatedInputTypeForMcp(
    const TSharedPtr<FJsonObject> &Payload);
// Where a simulated key may go. Any: the running game, else the editor widget with keyboard focus. Game: the game
// only, so a key no play session takes is sent nowhere (bRoutedToPIE false). Editor: the editor only.
enum class EMcpKeyTarget : uint8 { Any, Game, Editor };
void SimulateEditorInputForMcp(const FString &InputType, const FString &Key,
                               const TSharedPtr<FJsonObject> &Payload,
                               bool &bSuccess, bool &bRoutedToPIE,
                               bool &bHandledByPIE, bool &bHandledBySlate,
                               FString &Message, EMcpKeyTarget Target = EMcpKeyTarget::Any);
// Lets go of a held key where it went down: the game, or the editor.
inline void ReleaseKeyForMcp(const FString &Key, EMcpKeyTarget Target) {
  bool bOk = false, bRouted = false, bPIE = false, bSlate = false;
  FString Unused;
  SimulateEditorInputForMcp(TEXT("key_up"), Key, MakeShared<FJsonObject>(), bOk, bRouted, bPIE, bSlate, Unused, Target);
}
void AddInputPawnForMcp(const TSharedPtr<FJsonObject> &Resp);
// widget_list / widget_click: drive the PIE session's live UMG by reflection
// instead of the OS cursor. Fills Resp and returns whether the call succeeded.
bool SimulateLiveWidgetInputForMcp(const FString &InputType,
                                   const TSharedPtr<FJsonObject> &Payload,
                                   const TSharedPtr<FJsonObject> &Resp,
                                   FString &Message);
// While a widget inside the PIE viewport holds keyboard focus, sends the key through Slate's focus path (as a real
// key arrives) and returns true with bOutHandled and OutNote, a sentence naming the focused widget; returns false,
// sending nothing, otherwise.
bool RouteKeyToFocusedPieWidgetForMcp(const FKey &Key, EInputEvent InputEvent, bool &bOutHandled, FString &OutNote);
// control_editor start_video_capture, stop_video_capture, video_capture_status (McpEditorVideoCapture.cpp); false
// for any other action.
bool HandleVideoCaptureForMcp(UEngineWireSubsystem *Self, const FString &LowerSub, const FString &RequestId,
                              const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// configure_editor close_tab (McpEditorTabs.cpp).
bool HandleCloseEditorTabForMcp(UEngineWireSubsystem *Self, const FString &RequestId,
                                const TSharedPtr<FJsonObject> &Payload,
                                TSharedPtr<FMcpBridgeWebSocket> Socket);
// Owner.Name of the live game widget that holds keyboard focus (a title screen's Play button), empty when none.
FString FocusedPieWidgetForMcp();
// True while the play viewport, or a widget inside it, holds keyboard focus: Slate would hand a key to the game.
bool PieViewportHasFocusForMcp();
// Drop every live Enhanced Input hold. The holds run on the core ticker, which
// outlives this module, so a delegate still registered when the module unloads
// would call into code that is no longer there -- and Live Coding unloads this
// module routinely. Call from subsystem shutdown.
void StopAllEnhancedInputHoldsForMcp();
// From UE 5.7 applying an undo step that holds an enum's saved state crashes the editor: restoring the enum loads its
// values over the ones it holds, which UEnum::FNameData::Initialize asserts against. The enum editor makes such a step
// for each of its edits; undo, redo and a rollback refuse it instead. An edit through this server records the enum as a
// change it can apply (McpSafeOperations::FMcpEnumUndo), and its step passes.
inline bool McpStepRestoresEnum(const FTransaction *Step) {
#if MCP_UNDO_ENUM_RESTORE_CRASHES
  TArray<UObject *> Objects;
  if (Step && !McpSafeOperations::McpEnumChangeSteps().Contains(Step->GetContext().TransactionId)) {
    Step->GetTransactionObjects(Objects);
  }
  return Objects.ContainsByPredicate([](const UObject *Object) { return Object && Object->IsA<UEnum>(); });
#else
  return false;
#endif
}
