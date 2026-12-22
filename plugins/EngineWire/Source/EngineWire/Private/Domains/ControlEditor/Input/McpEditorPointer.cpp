#include "Domains/ControlEditor/Input/McpEditorPointer.h"
#include "Domains/ControlEditor/Input/McpEditorGameCursor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "UI/McpOwnerOnly.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GenericPlatform/ICursor.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"

namespace McpEditorPointerParts {
// Where the LAST synthetic move left the virtual pointer. Kept here rather than
// read back from FSlateApplication because the real cursor is deliberately no
// longer moved, so its position says nothing about this pointer's travel and a
// drag would compute its delta from whatever the person was doing elsewhere.
FVector2D &SyntheticCursorPos() {
  static FVector2D Position(0.0, 0.0);
  return Position;
}

FWidgetPath PathUnderPoint(const FVector2D &ScreenPosition) {
  FSlateApplication &SlateApp = FSlateApplication::Get();
  return SlateApp.LocateWindowUnderMouse(ScreenPosition, SlateApp.GetInteractiveTopLevelWindows());
}

// The innermost widgets Slate hit-tests at a screen point, outermost-last, so a
// click that went somewhere unintended says where it went.
FString DescribeWidgets(const FWidgetPath &Path) {
  if (!Path.IsValid() || Path.Widgets.Num() == 0) {
    return TEXT("nothing (no interactive Slate window covers that point - the "
                "editor window may be minimised or off-screen)");
  }
  TArray<FString> Names;
  const int32 Depth = FMath::Min(Path.Widgets.Num(), 4);
  for (int32 Index = 0; Index < Depth; ++Index) {
    const int32 FromLeaf = Path.Widgets.Num() - 1 - Index;
    Names.Add(Path.Widgets[FromLeaf].Widget->GetTypeAsString());
  }
  return FString::Join(Names, TEXT(" < "));
}

// Whether a pointer event reaches only the Play viewport the caller may see: the widget Slate finds at the point lies
// inside it, and so does the widget holding mouse capture, which takes every pointer event while it holds it.
bool LandsInPlayViewport(const FWidgetPath &Path) {
  UWorld *World = McpHandlerUtils::GetPlayWorld();
  UGameViewportClient *Client = World ? World->GetGameViewport() : nullptr;
  const TSharedPtr<SViewport> Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
  if (!Viewport.IsValid()) {
    return false;
  }
  const SWidget *const ViewportWidget = Viewport.Get();
  bool bOverViewport = false;
  for (int32 Index = 0; Index < Path.Widgets.Num() && !bOverViewport; ++Index) {
    bOverViewport = &Path.Widgets[Index].Widget.Get() == ViewportWidget;
  }
  const TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetCursorUser();
  const TSharedPtr<SWidget> Captor = User.IsValid() ? User->GetCursorCaptor() : nullptr;
  bool bCaptorInside = !Captor.IsValid();
  for (TSharedPtr<SWidget> Widget = Captor; Widget.IsValid() && !bCaptorInside; Widget = Widget->GetParentWidget()) {
    bCaptorInside = Widget.Get() == ViewportWidget;
  }
  return bOverViewport && bCaptorInside;
}

FVector2D PointOf(const TSharedPtr<FJsonObject> &Payload) {
  double X = 0, Y = 0;
  Payload->TryGetNumberField(TEXT("x"), X);
  Payload->TryGetNumberField(TEXT("y"), Y);
  return FVector2D(X, Y);
}
} // namespace McpEditorPointerParts

bool SimulateMouseClickForMcp(const TSharedPtr<FJsonObject> &Payload, bool &bSuccess, bool &bHandledBySlate,
                              FString &Message) {
  using namespace McpEditorPointerParts;
  const FVector2D Position = PointOf(Payload);
  const FWidgetPath Path = PathUnderPoint(Position);
  // Checked before anything moves: the pointer, the hover and the click would all reach an editor window.
  if (!LandsInPlayViewport(Path) && McpHandlerUtils::EditorWindowsWithheld()) {
    Message = McpHandlerUtils::WithheldEditorMessage;
    return false;
  }
  if (Path.IsValid() && McpOwnerOnly::Holds(Path.GetLastWidget())) {
    Message = McpOwnerOnly::Refused;
    return true;
  }
  FString Button = TEXT("left");
  Payload->TryGetStringField(TEXT("button"), Button);

  FKey MouseButtonKey = EKeys::LeftMouseButton;
  if (Button.ToLower() == TEXT("right")) {
    MouseButtonKey = EKeys::RightMouseButton;
  } else if (Button.ToLower() == TEXT("middle")) {
    MouseButtonKey = EKeys::MiddleMouseButton;
  }

  FSlateApplication &SlateApp = FSlateApplication::Get();
  TSet<FKey> PressedButtons;
  PressedButtons.Add(MouseButtonKey);

  // Slate widgets (SButton, SComboBox, ...) gate clicks on
  // GetEffectingButton(); the EffectingButton-less FPointerEvent
  // constructor leaves it as an invalid FKey, so synthetic clicks never
  // trigger any editor UI. Use the EffectingButton-aware constructor and
  // mirror platform behaviour: down carries the button in PressedButtons,
  // up carries an empty set.
  // Name what is actually under (x, y) BEFORE dispatching. A synthetic click
  // that lands on a full-screen scrim, a stale overlay or the wrong panel
  // answers handledBySlate:true exactly like a click that pressed the button
  // the caller meant, so without this the only way to tell them apart is to
  // screenshot and guess at coordinates.
  const FString HitWidgetSummary = DescribeWidgets(Path);

  // Carry our own move INTO the click, in this same dispatch. Slate
  // synthesizes a mouse-move from the REAL cursor position every frame, so a
  // hover established by a separate simulate_input(mouse_move) call is wiped
  // out long before the caller's next request arrives -- and SButton only
  // fires OnClicked when the release lands on a widget it still considers
  // hovered. That is why a move+click pair used to work only while the
  // hardware cursor happened to be sitting on the button. Moving first here
  // makes the click land where it says it lands, wherever the real mouse is.
  // ...and borrow the hardware cursor for the duration of the click only.
  // A purely synthetic move is not enough: SButton fires OnClicked only when
  // the release lands on a widget Slate still considers hovered, and Slate
  // recomputes hover every frame from the REAL cursor, so the hover is gone
  // before the release. Parking the cursor on the target permanently is what
  // made automation unusable alongside other work, so put it back where the
  // person left it as soon as the release has been routed: they see at most a
  // single-frame blip instead of losing their pointer.
  TSharedPtr<ICursor> PlatformCursor = SlateApp.GetPlatformCursor();
  const FVector2D RestoreCursorTo = PlatformCursor.IsValid() ? FVector2D(PlatformCursor->GetPosition()) : Position;
  if (PlatformCursor.IsValid()) {
    PlatformCursor->SetPosition(static_cast<int32>(Position.X), static_cast<int32>(Position.Y));
  }
  TSet<FKey> NoButtons;
  FPointerEvent PreClickMove(0, Position, SyntheticCursorPos(), NoButtons, EKeys::Invalid, 0.0f, FModifierKeysState());
  SlateApp.ProcessMouseMoveEvent(PreClickMove);
  SyntheticCursorPos() = Position;

  FPointerEvent MouseDownEvent(0, Position, Position, PressedButtons, MouseButtonKey, 0.0f, FModifierKeysState());
  const bool bDownHandled = SlateApp.ProcessMouseButtonDownEvent(nullptr, MouseDownEvent);

  TSet<FKey> ReleasedButtons;
  FPointerEvent MouseUpEvent(0, Position, Position, ReleasedButtons, MouseButtonKey, 0.0f, FModifierKeysState());
  const bool bUpHandled = SlateApp.ProcessMouseButtonUpEvent(MouseUpEvent);
  if (PlatformCursor.IsValid()) {
    PlatformCursor->SetPosition(static_cast<int32>(RestoreCursorTo.X), static_cast<int32>(RestoreCursorTo.Y));
  }
  bHandledBySlate = bDownHandled || bUpHandled;
  bSuccess = true;

  // A click can be "handled" and still never reach the widget at (x, y):
  // while something holds mouse capture, Slate delivers straight to the
  // captor and skips hit-testing entirely. The usual case is a PIE session
  // whose viewport still owns the mouse because the game never called
  // SetInputMode_UIOnly/GameAndUI -- every click then answers
  // handledBySlate:true while the on-screen button is never pressed. Name the
  // captor so that is visible here instead of at the next screenshot.
  FString CaptorName;
  if (TSharedPtr<FSlateUser> CursorUser = SlateApp.GetCursorUser()) {
    if (TSharedPtr<SWidget> Captor = CursorUser->GetCursorCaptor()) {
      CaptorName = Captor->GetTypeAsString();
    }
  }
  Message = CaptorName.IsEmpty()
                ? FString::Printf(TEXT("Mouse click at (%f, %f) reached %s"), Position.X, Position.Y,
                                  *HitWidgetSummary)
                : FString::Printf(TEXT("Mouse click at (%f, %f) was delivered to the widget holding mouse capture "
                                       "(%s), NOT to whatever is drawn at those coordinates."),
                                  Position.X, Position.Y, *CaptorName);
  return true;
}

bool SimulateMouseMoveForMcp(const TSharedPtr<FJsonObject> &Payload, bool &bSuccess, bool &bRoutedToPIE,
                             bool &bHandledByPIE, bool &bHandledBySlate, FString &Message) {
  using namespace McpEditorPointerParts;
  const FVector2D Position = PointOf(Payload);
  if (McpSimulateGameMouseMove(Position.X, Position.Y, bSuccess, bRoutedToPIE, bHandledByPIE, Message)) {
    return true; // a running game takes x and y as pixels of its own viewport
  }
  // No game the caller may see runs, so the move would hover the editor's windows.
  if (McpHandlerUtils::EditorWindowsWithheld()) {
    Message = McpHandlerUtils::WithheldEditorMessage;
    return false;
  }

  // SetCursorPos drives the REAL system cursor: it yanked the pointer out of
  // whatever the person was doing on another window, and the editor grabbing
  // focus to receive it made automation unusable alongside any other work.
  // Slate routes a pointer event by the position carried ON the event, not by
  // where the hardware cursor happens to be, so a synthetic move updates
  // hover and drag state for the widgets under (x, y) while the person's
  // actual mouse stays exactly where they left it.
  FSlateApplication &SlateApp = FSlateApplication::Get();
  TSet<FKey> NoButtons;
  FPointerEvent MoveEvent(0, Position, SyntheticCursorPos(), NoButtons, EKeys::Invalid, 0.0f, FModifierKeysState());
  bHandledBySlate = SlateApp.ProcessMouseMoveEvent(MoveEvent);
  SyntheticCursorPos() = Position;
  bSuccess = true;
  Message = FString::Printf(
      TEXT("Mouse moved to (%f, %f) synthetically; the system cursor was NOT moved and no window was focused."),
      Position.X, Position.Y);
  return true;
}
