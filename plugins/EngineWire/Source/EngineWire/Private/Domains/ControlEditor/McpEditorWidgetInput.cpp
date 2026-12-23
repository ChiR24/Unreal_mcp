#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Domains/ControlEditor/Input/McpEditorWidgetList.h"
#include "Domains/ControlEditor/Input/McpEditorWidgetReach.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/PanelWidget.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/WidgetComponent.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace {
// Press / toggle / set exactly as the widget's own events would fire for a
// player, so the Blueprint handlers bound to them run -- without the OS cursor.
bool DriveWidgetForMcp(UWidget *Widget, const TSharedPtr<FJsonObject> &Payload,
                       FString &Message) {
  if (UButton *Button = Cast<UButton>(Widget)) {
    Button->OnPressed.Broadcast();
    Button->OnReleased.Broadcast();
    Button->OnClicked.Broadcast();
    Message = TEXT("pressed");
    return true;
  }
  if (UCheckBox *Box = Cast<UCheckBox>(Widget)) {
    const bool bChecked = !Box->IsChecked();
    Box->SetIsChecked(bChecked);
    Box->OnCheckStateChanged.Broadcast(bChecked);
    Message = bChecked ? TEXT("checked") : TEXT("unchecked");
    return true;
  }
  if (USlider *Slider = Cast<USlider>(Widget)) {
    double Value = 0.0;
    if (!Payload->TryGetNumberField(TEXT("value"), Value)) {
      Message = TEXT("a Slider needs `value`, the value to drag it to");
      return false;
    }
    Slider->SetValue(static_cast<float>(Value));
    Slider->OnValueChanged.Broadcast(Slider->GetValue());
    Message = FString::Printf(TEXT("set to %g"), Slider->GetValue());
    return true;
  }
  // A text field takes what a player types, then the commit Enter gives: the chat box or name field a game reads.
  FString Typed;
  if (IsTextFieldForMcp(Widget) && !Payload->TryGetStringField(TEXT("typedText"), Typed)) {
    Message = FString::Printf(TEXT("is a %s; it needs `typedText`, the text to type into it"), *Widget->GetClass()->GetName());
    return false;
  }
  if (TypeIntoTextFieldForMcp(Widget, FText::FromString(Typed))) {
    Message = FString::Printf(TEXT("typed \"%s\" and committed"), *Typed);
    return true;
  }
  Message = FString::Printf(
      TEXT("is a %s; widget_click drives a Button, CheckBox, Slider or text field"),
      *Widget->GetClass()->GetName());
  return false;
}

bool ClickLiveWidgetForMcp(const TSharedPtr<FJsonObject> &Payload,
                           const TSharedPtr<FJsonObject> &Resp,
                           FString &Message) {
  FString Target;
  Payload->TryGetStringField(TEXT("widget"), Target);
  FString OwnerFilter;
  FString WidgetName = Target;
  Target.Split(TEXT("."), &OwnerFilter, &WidgetName);
  if (WidgetName.IsEmpty()) {
    Message = TEXT("widget_click needs `widget`: a widget name, or Owner.Name "
                   "when several live widgets share it (widget_list shows both).");
    return false;
  }

  TArray<TPair<UUserWidget *, UWidget *>> Matches;
  for (UUserWidget *Owner : LiveUserWidgetsForMcp()) {
    if (!OwnerFilter.IsEmpty() && OwnerLabelForMcp(Owner) != OwnerFilter &&
        Owner->GetName() != OwnerFilter) {
      continue;
    }
    if (UWidget *Found = Owner->WidgetTree->FindWidget(FName(*WidgetName))) {
      Matches.Add({Owner, Found});
    }
  }
  if (Matches.Num() != 1) {
    TArray<FString> Names;
    // By object when two owners are of one class (the same menu on two actors): the class name told them apart not at all.
    for (const TPair<UUserWidget *, UWidget *> &Match : Matches) {
      const bool bShared = Matches.ContainsByPredicate([&Match](const auto &Other) { return Other.Key != Match.Key && Other.Key->GetClass() == Match.Key->GetClass(); });
      Names.Add((bShared ? Match.Key->GetName() : OwnerLabelForMcp(Match.Key)) + TEXT(".") + Match.Value->GetName());
    }
    Message = Matches.Num() == 0
                  ? FString::Printf(TEXT("No live widget named '%s' in the PIE "
                                         "session; call widget_list to see what is on screen."),
                                    *Target)
                  : FString::Printf(TEXT("'%s' is ambiguous: %s. Name one as Owner.Name."),
                                    *Target, *FString::Join(Names, TEXT(", ")));
    return false;
  }

  UUserWidget *Owner = Matches[0].Key;
  UWidget *Widget = Matches[0].Value;
  const FString Label = OwnerLabelForMcp(Owner) + TEXT(".") + Widget->GetName();
  Resp->SetStringField(TEXT("widget"), Label);
  Resp->SetStringField(TEXT("widgetType"), Widget->GetClass()->GetName());
  const bool bEnabled = EnabledForMcp(Widget);
  if (!bEnabled || !ShownForMcp(Widget)) {
    Message = FString::Printf(TEXT("%s is %s, or a panel holding it is, so a player could not press it."),
                              *Label, bEnabled ? TEXT("hidden") : TEXT("disabled"));
    return false;
  }
  FString Outcome;
  const bool bDriven = DriveWidgetForMcp(Widget, Payload, Outcome);
  Message = FString::Printf(TEXT("%s %s"), *Label, *Outcome);
  return bDriven;
}

// A minimized window is never painted, and UMG ticks a user widget while it paints it, so the Delay nodes of a
// widget graph and its animations stand still: a stage card meant to clear itself after two seconds stayed up
// for as long as the editor was minimized, and widget_list kept listing it with nothing to say why.
void WarnWhenPieWindowMinimizedForMcp(const TSharedPtr<FJsonObject> &Resp) {
  UWorld *PlayWorld = McpHandlerUtils::GetPlayWorld();
  UGameViewportClient *Viewport = PlayWorld ? PlayWorld->GetGameViewport() : nullptr;
  TSharedPtr<SWindow> Window;
  if (Viewport) {
    Window = Viewport->GetWindow();
  }
  // Once per play session: a caller pressing through a menu read the same paragraph on every click.
  static TWeakObjectPtr<UWorld> WarnedWorld;
  if (Window.IsValid() && Window->IsWindowMinimized() && WarnedWorld.Get() != PlayWorld) {
    WarnedWorld = PlayWorld;
    McpHandlerUtils::AppendWarning(Resp,
        TEXT("The window showing Play In Editor is minimized, so its widgets are not painted and do not tick: "
             "Delay nodes in a widget graph and widget animations stand still until it is restored "
             "(control_editor.configure_editor setting window)."));
  }
}
} // namespace

// A real key goes through Slate's focus path first, so a menu button the game has focused takes Enter or Space
// and the arrows move focus between buttons; only what it leaves bubbles up to the viewport and the game. Keys
// sent straight to the viewport client never reached a focused UMG button. Only while a widget inside the PIE
// viewport holds focus: otherwise Slate would hand the key to whatever editor panel has focus.
bool RouteKeyToFocusedPieWidgetForMcp(const FKey &Key, const EInputEvent InputEvent, bool &bOutHandled,
                                      FString &OutNote) {
  UWorld *PlayWorld = McpHandlerUtils::GetPlayWorld();
  UGameViewportClient *Viewport = PlayWorld ? PlayWorld->GetGameViewport() : nullptr;
  const TSharedPtr<SViewport> ViewportWidget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
  FSlateApplication &SlateApp = FSlateApplication::Get();
  if (!ViewportWidget.IsValid() || !SlateApp.HasUserFocusedDescendants(ViewportWidget.ToSharedRef(), 0)) {
    return false;
  }
  // Named before the key lands: a pressed button can close its menu and take the focus with it.
  const FString Focused = FocusedPieWidgetForMcp();
  if (!Focused.IsEmpty()) {
    OutNote = FString::Printf(TEXT(". It went to %s first, the widget holding keyboard focus, as a real key does (a "
                                   "focused button takes Space and Enter as a press), so the game's own controls may "
                                   "not have seen it"),
                              *Focused);
  }
  const FKeyEvent KeyEvent(Key, FModifierKeysState(), 0, false, 0, 0);
  bOutHandled = InputEvent == IE_Released ? SlateApp.ProcessKeyUpEvent(KeyEvent) : SlateApp.ProcessKeyDownEvent(KeyEvent);
  return true;
}

// The play viewport itself, or a widget inside it, holds keyboard focus, so a key sent through Slate reaches the game.
bool PieViewportHasFocusForMcp() {
  UWorld *PlayWorld = McpHandlerUtils::GetPlayWorld();
  UGameViewportClient *Viewport = PlayWorld ? PlayWorld->GetGameViewport() : nullptr;
  const TSharedPtr<SViewport> ViewportWidget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
  return ViewportWidget.IsValid() && ViewportWidget->HasAnyUserFocusOrFocusedDescendants();
}

// A title screen left up with its Play button focused took every jump key as a press, and the replies only said
// the pawn never moved.
FString FocusedPieWidgetForMcp() {
  for (UUserWidget *Owner : LiveUserWidgetsForMcp()) {
    if (Owner->HasKeyboardFocus()) {
      return OwnerLabelForMcp(Owner);
    }
    FString Found;
    Owner->WidgetTree->ForEachWidget([&](UWidget *Child) {
      if (Found.IsEmpty() && Child && Child->HasKeyboardFocus()) {
        Found = OwnerLabelForMcp(Owner) + TEXT(".") + Child->GetName();
      }
    });
    if (!Found.IsEmpty()) {
      return Found;
    }
  }
  return FString();
}

bool SimulateLiveWidgetInputForMcp(const FString &InputType,
                                   const TSharedPtr<FJsonObject> &Payload,
                                   const TSharedPtr<FJsonObject> &Resp,
                                   FString &Message) {
  WarnWhenPieWindowMinimizedForMcp(Resp);
  if (InputType == TEXT("widget_list")) {
    return ListLiveWidgetsForMcp(Resp, Message);
  }
  return ClickLiveWidgetForMcp(Payload, Resp, Message);
}
