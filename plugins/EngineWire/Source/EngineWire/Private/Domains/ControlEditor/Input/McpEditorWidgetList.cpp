// Copyright (c) 2025 EngineWire Contributors
//
// simulate_input widget_list and the live widgets widget_click looks in (McpEditorWidgetList.h).

#include "Domains/ControlEditor/Input/McpEditorWidgetList.h"
#include "Domains/ControlEditor/Input/McpEditorWidgetReach.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/PanelWidget.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/WidgetComponent.h"
#include "Editor.h"
#include "UObject/UObjectIterator.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

// The widget component showing Widget in the play world, if any: a health bar or a menu drawn on the screen or on a
// surface. Its widget is never added to the viewport itself, so widget_list and widget_click left every one out.
static const UWidgetComponent *ShownByComponentForMcp(const UUserWidget *Widget) {
  for (TObjectIterator<UWidgetComponent> It; It; ++It) {
    if (IsValid(*It) && It->GetWorld() == Widget->GetWorld() && It->GetUserWidgetObject() == Widget && It->IsVisible()) {
      return *It;
    }
  }
  return nullptr;
}

// The user widgets a PIE player can actually see: in the play world, and added to the viewport, nested in a panel of
// one that is, or shown by a widget component.
TArray<UUserWidget *> LiveUserWidgetsForMcp() {
  TArray<UUserWidget *> Widgets;
  UWorld *PlayWorld = McpHandlerUtils::GetPlayWorld();
  if (!PlayWorld) {
    return Widgets;
  }
  for (TObjectIterator<UUserWidget> It; It; ++It) {
    UUserWidget *Widget = *It;
    if (IsValid(Widget) && Widget->WidgetTree &&
        !Widget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) &&
        Widget->GetWorld() == PlayWorld &&
        (Widget->IsInViewport() || Widget->GetParent() != nullptr || ShownByComponentForMcp(Widget))) {
      Widgets.Add(Widget);
    }
  }
  return Widgets;
}

bool IsDrivableWidgetForMcp(const UWidget *Widget) {
  return Widget->IsA<UButton>() || Widget->IsA<UCheckBox>() ||
         Widget->IsA<USlider>() || IsTextFieldForMcp(Widget);
}

// "WBP_MainMenu" names the widget whose class is WBP_MainMenu_C, so the owner
// half of Owner.Name reads the way the asset is named.
FString OwnerLabelForMcp(const UUserWidget *Owner) {
  FString Label = Owner->GetClass()->GetName();
  Label.RemoveFromEnd(TEXT("_C"));
  return Label;
}

static TSharedPtr<FJsonObject> DescribeWidgetForMcp(UWidget *Widget) {
  TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
  Entry->SetStringField(TEXT("name"), Widget->GetName());
  Entry->SetStringField(TEXT("type"), Widget->GetClass()->GetName());
  Entry->SetBoolField(TEXT("enabled"), Widget->GetIsEnabled());
  Entry->SetBoolField(TEXT("visible"), ShownForMcp(Widget));
  if (Widget->HasKeyboardFocus()) {
    Entry->SetBoolField(TEXT("focused"), true);
  }
  if (UButton *Button = Cast<UButton>(Widget)) {
    if (UTextBlock *Label = Cast<UTextBlock>(Button->GetContent())) {
      Entry->SetStringField(TEXT("text"), Label->GetText().ToString());
    }
  } else if (USlider *Slider = Cast<USlider>(Widget)) {
    Entry->SetNumberField(TEXT("value"), Slider->GetValue());
  } else if (UCheckBox *Box = Cast<UCheckBox>(Widget)) {
    Entry->SetBoolField(TEXT("checked"), Box->IsChecked());
  } else if (FString Typed; ReadTextFieldForMcp(Widget, Typed)) {
    Entry->SetStringField(TEXT("text"), Typed);
  }
  return Entry;
}

bool ListLiveWidgetsForMcp(const TSharedPtr<FJsonObject> &Resp,
                           FString &Message) {
  TArray<TSharedPtr<FJsonValue>> Owners;
  for (UUserWidget *Owner : LiveUserWidgetsForMcp()) {
    TArray<TSharedPtr<FJsonValue>> Children;
    TArray<FString> Texts;
    Owner->WidgetTree->ForEachWidget([&Children, &Texts](UWidget *Child) {
      if (Child && IsDrivableWidgetForMcp(Child)) {
        Children.Add(MakeShared<FJsonValueObject>(DescribeWidgetForMcp(Child)));
      } else if (const UTextBlock *Text = Cast<UTextBlock>(Child)) {
        // What the player reads that is no button's label: a list built at runtime showed as rows with nothing in them.
        if (ShownForMcp(Text) && !Cast<UButton>(Text->GetParent()) && !Text->GetText().IsEmpty() && Texts.Num() < 20) {
          Texts.Add(Text->GetText().ToString());
        }
      }
    });
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("userWidget"), OwnerLabelForMcp(Owner));
    Entry->SetStringField(TEXT("object"), Owner->GetName());
    Entry->SetBoolField(TEXT("inViewport"), Owner->IsInViewport());
    // A widget made at runtime and added to another's panel, such as a list row, is shown inside that widget.
    const UPanelWidget *Panel = Owner->IsInViewport() ? nullptr : Owner->GetParent();
    if (const UUserWidget *Outer = Panel ? Panel->GetTypedOuter<UUserWidget>() : nullptr) {
      Entry->SetStringField(TEXT("in"), Outer->GetName() + TEXT(".") + Panel->GetName());
    } else if (const UWidgetComponent *Shown = Panel ? nullptr : ShownByComponentForMcp(Owner)) {
      Entry->SetStringField(TEXT("in"), Shown->GetOwner()->GetActorNameOrLabel() + TEXT(".") + Shown->GetName() +
          (Shown->GetWidgetSpace() == EWidgetSpace::Screen ? TEXT(" (on screen)") : TEXT(" (in the world)")));
    }
    if (Texts.Num() > 0) {
      Entry->SetArrayField(TEXT("texts"), McpHandlerUtils::ToJsonStringArray(Texts));
    }
    Entry->SetArrayField(TEXT("children"), Children);
    Owners.Add(MakeShared<FJsonValueObject>(Entry));
  }
  Resp->SetArrayField(TEXT("widgets"), Owners);
  if (!McpHandlerUtils::IsPlaySessionRunning()) {
    Message = TEXT("No PIE session is running, so there is no live UI to list.");
    return false;
  }
  Message = FString::Printf(TEXT("%d live user widget(s) in the PIE session."),
                            Owners.Num());
  return true;
}

