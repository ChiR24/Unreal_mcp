#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Domains/ControlEditor/Input/McpEditorPointer.h"
#include "UI/McpOwnerOnly.h"

#include "Framework/Application/SlateApplication.h"

namespace {
bool RouteKeyToPIEForMcp(const FKey &InputKey, const EInputEvent InputEvent,
                         bool &bOutHandledByPIE) {
  bOutHandledByPIE = false;
  if (!McpHandlerUtils::IsPlaySessionRunning() || !GEngine) {
    return false;
  }

  UWorld *PlayWorld = McpHandlerUtils::GetPlayWorld();
  if (!PlayWorld) {
    return false;
  }

  APlayerController *PlayerController = PlayWorld->GetFirstPlayerController();
  // Rebuild the key maps ONCE per PlayerInput, never per event. Calling
  // ForceRebuildingKeyMaps on every injected key resets the input state
  // machine mid-stream, so a second key pressed while an action is already
  // in flight never raises Enhanced Input's Started. That made a held move
  // key plus a jump impossible to drive: the pawn jumped fine standing
  // still, and never left the ground while running.
  static TWeakObjectPtr<UPlayerInput> LastRebuiltInput;
  if (PlayerController && PlayerController->PlayerInput &&
      LastRebuiltInput.Get() != PlayerController->PlayerInput) {
    PlayerController->PlayerInput->ForceRebuildingKeyMaps(false);
    LastRebuiltInput = PlayerController->PlayerInput;
  }

  const float AmountDepressed = InputEvent == IE_Released ? 0.0f : 1.0f;
#if MCP_CONTROL_HAS_INPUT_DEVICE_ID
  const FInputDeviceId InputDevice =
      IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
#else
  const int32 InputControllerId = 0;
#endif

  auto RouteKeyToPlayerController = [&]() -> bool {
    if (!PlayerController) {
      return false;
    }

#if MCP_CONTROL_HAS_SIMULATED_INPUT_EVENT_ARGS
    bOutHandledByPIE = PlayerController->InputKey(
        FInputKeyEventArgs::CreateSimulated(InputKey, InputEvent,
                                            AmountDepressed, 1, InputDevice));
#elif MCP_CONTROL_HAS_INPUT_DEVICE_ID
    bOutHandledByPIE = PlayerController->InputKey(FInputKeyParams(
        InputKey, InputEvent, static_cast<double>(AmountDepressed),
        InputKey.IsGamepadKey(), InputDevice));
#else
    bOutHandledByPIE = PlayerController->InputKey(FInputKeyParams(
        InputKey, InputEvent, static_cast<double>(AmountDepressed),
        InputKey.IsGamepadKey()));
#endif
    return true;
  };

  if (UGameViewportClient *GameViewportClient = PlayWorld->GetGameViewport()) {
    FViewport *GameViewport = GameViewportClient->GetGameViewport();
    if (GameViewport) {
#if MCP_CONTROL_HAS_INPUT_DEVICE_ID
      ULocalPlayer *TargetPlayer =
          GEngine->GetLocalPlayerFromInputDevice(GameViewportClient,
                                                 InputDevice);
#else
      ULocalPlayer *TargetPlayer =
          GEngine->GetLocalPlayerFromControllerId(GameViewportClient,
                                                  InputControllerId);
#endif
      const bool bViewportHadTargetController =
          TargetPlayer && TargetPlayer->PlayerController;
      FScopedConditionalWorldSwitcher WorldSwitcher(GameViewportClient);
#if MCP_CONTROL_HAS_SIMULATED_INPUT_EVENT_ARGS
      FInputKeyEventArgs KeyArgs(GameViewport, InputDevice, InputKey,
                                 InputEvent, AmountDepressed, false,
                                 FPlatformTime::Cycles64());
#elif MCP_CONTROL_HAS_INPUT_DEVICE_ID
      FInputKeyEventArgs KeyArgs(GameViewport, InputDevice, InputKey,
                                 InputEvent, AmountDepressed, false);
#else
      FInputKeyEventArgs KeyArgs(GameViewport, InputControllerId, InputKey,
                                 InputEvent, AmountDepressed, false);
#endif
      bOutHandledByPIE = GameViewportClient->InputKey(KeyArgs);
      if (bOutHandledByPIE || bViewportHadTargetController) {
        return true;
      }

      return RouteKeyToPlayerController();
    }
  }

  return RouteKeyToPlayerController();
}

bool SimulateKeyInputForMcp(const FString &Key, const EInputEvent InputEvent, const TCHAR *Verb, EMcpKeyTarget Target,
                            bool &bSuccess, bool &bRoutedToPIE, bool &bHandledByPIE, bool &bHandledBySlate,
                            FString &Message) {
  if (Key.IsEmpty()) {
    Message = InputEvent == IE_Released ? TEXT("Key parameter required for key_up") : TEXT("Key parameter required for key_down");
    return true;
  }

  FKey InputKey(*Key);
  if (!InputKey.IsValid()) {
    Message = FString::Printf(TEXT("Invalid key: %s"), *Key);
    return true;
  }

  // A release that names no target goes where its press went, not wherever input goes now: a key pressed in the
  // editor was let go into a game started since, and one pressed into a game into the editor once Play stopped. A
  // game press keeps its play world, and once that world stopped or was replaced there is nothing left to let go.
  // A release with no recorded press (a module reload lost it) is still routed as asked, so no key stays stuck.
  struct FPress { EMcpKeyTarget Target = EMcpKeyTarget::Any; TWeakObjectPtr<UWorld> World; };
  static TMap<FString, FPress> PressedTo;
  UWorld *const PlayWorld = McpHandlerUtils::GetPlayWorld();
  const bool bRecall = InputEvent == IE_Released && Target == EMcpKeyTarget::Any;
  const FPress Press = bRecall ? PressedTo.FindRef(Key) : FPress{Target, PlayWorld};
  const bool bWorldGone = Press.Target == EMcpKeyTarget::Game && Press.World.Get() != PlayWorld;
  Target = Press.Target;
  // A menu widget the game focused takes the key through Slate first, as a real key reaches it.
  FString FocusNote;
  bRoutedToPIE = !bWorldGone && Target != EMcpKeyTarget::Editor &&
                 (RouteKeyToFocusedPieWidgetForMcp(InputKey, InputEvent, bHandledBySlate, FocusNote) ||
                  RouteKeyToPIEForMcp(InputKey, InputEvent, bHandledByPIE));
  // For the game only, a key no play session took goes nowhere: Delete or End on a focused editor panel runs that
  // panel's command, which a caller driving the game never asked for. For the editor only, nothing goes through
  // Slate while the play viewport holds focus (Play started after an editor press): Slate would hand it to the game.
  const bool bToEditor = !bRoutedToPIE && Target != EMcpKeyTarget::Game &&
                         !(Target == EMcpKeyTarget::Editor && PieViewportHasFocusForMcp());
  // Through Slate the key reaches whichever editor window has focus, and a caller held to paths gets none of them:
  // refused before anything is sent or recorded, so no press of its own is left for a release to recall.
  if (bToEditor && McpHandlerUtils::EditorWindowsWithheld()) {
    Message = McpHandlerUtils::WithheldEditorMessage;
    return false;
  }
  // Space or Enter presses the focused control, so a press there is the owner's too. A release alone presses nothing.
  if (bToEditor && InputEvent == IE_Pressed && McpOwnerOnly::Holds(FSlateApplication::Get().GetUserFocusedWidget(0))) {
    Message = McpOwnerOnly::Refused;
    return true;
  }
  if (bToEditor) {
    FSlateApplication &SlateApp = FSlateApplication::Get();
    FKeyEvent KeyEvent(InputKey, FModifierKeysState(), 0, false, 0, 0);
    bHandledBySlate = InputEvent == IE_Released ? SlateApp.ProcessKeyUpEvent(KeyEvent) : SlateApp.ProcessKeyDownEvent(KeyEvent);
  }
  // A press that reached nothing leaves no destination behind, and a release forgets it.
  if (InputEvent == IE_Released || !(bRoutedToPIE || bToEditor)) {
    PressedTo.Remove(Key);
  } else {
    PressedTo.Add(Key, bRoutedToPIE ? FPress{EMcpKeyTarget::Game, PlayWorld} : FPress{EMcpKeyTarget::Editor});
  }
  bSuccess = true;
  Message = bRoutedToPIE
                ? FString::Printf(TEXT("%s: %s (delivered to PIE)%s"), Verb, *Key, *FocusNote)
                : FString::Printf(TEXT("%s: %s"), Verb, *Key);
  return true;
}
}

FString NormalizeSimulatedInputTypeForMcp(const TSharedPtr<FJsonObject> &Payload) {
  FString InputType = McpGetFirstStringField(Payload, {TEXT("type"), TEXT("inputType")});
  FString InputAction;
  Payload->TryGetStringField(TEXT("inputAction"), InputAction);
  if (InputType.IsEmpty()) {
    InputType = InputAction;
  }

  InputType = InputType.ToLower();
  InputAction = InputAction.ToLower();
  if ((InputType == TEXT("key") || InputType == TEXT("keyboard")) &&
      !InputAction.IsEmpty()) {
    InputType = InputAction;
  }

  if (InputType == TEXT("press") || InputType == TEXT("pressed") ||
      InputType == TEXT("down")) {
    return TEXT("key_down");
  }
  if (InputType == TEXT("release") || InputType == TEXT("released") ||
      InputType == TEXT("up")) {
    return TEXT("key_up");
  }
  if (InputType == TEXT("key") || InputType == TEXT("tap") || InputType == TEXT("key_press")) {
    return TEXT("key_tap");
  }
  if (InputType == TEXT("click")) {
    return TEXT("mouse_click");
  }
  if (InputType == TEXT("move")) {
    return TEXT("mouse_move");
  }
  return InputType;
}

bool SimulateEditorInputForMcp(const FString &InputType, const FString &Key, const TSharedPtr<FJsonObject> &Payload,
                               bool &bSuccess, bool &bRoutedToPIE, bool &bHandledByPIE, bool &bHandledBySlate,
                               FString &Message, EMcpKeyTarget Target) {
  if (InputType == TEXT("key_down") || InputType == TEXT("keydown")) {
    return SimulateKeyInputForMcp(Key, IE_Pressed, TEXT("Key down"), Target, bSuccess, bRoutedToPIE, bHandledByPIE,
                                  bHandledBySlate, Message);
  }
  if (InputType == TEXT("key_up") || InputType == TEXT("keyup")) {
    return SimulateKeyInputForMcp(Key, IE_Released, TEXT("Key up"), Target, bSuccess, bRoutedToPIE, bHandledByPIE,
                                  bHandledBySlate, Message);
  }
  if (InputType == TEXT("mouse_click")) {
    return SimulateMouseClickForMcp(Payload, bSuccess, bHandledBySlate, Message);
  }
  if (InputType == TEXT("mouse_move")) {
    return SimulateMouseMoveForMcp(Payload, bSuccess, bRoutedToPIE, bHandledByPIE, bHandledBySlate, Message);
  }
  Message = FString::Printf(
      TEXT("Unknown input type: %s. Supported: key_down, key_up, key_tap, mouse_click, mouse_move"), *InputType);
  return true;
}
