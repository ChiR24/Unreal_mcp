#include "Domains/ControlEditor/Input/McpEditorWidgetReach.h"

#include "Blueprint/UserWidget.h"
#include "Components/EditableText.h"
#include "Components/Widget.h"
#include "Components/EditableTextBox.h"
#include "Components/MultiLineEditableTextBox.h"
#include "Components/PanelWidget.h"

namespace {
// The three fields share no base with SetText and the two delegates, so each is driven the same way by its own type.
template <typename TField> bool TypeInto(UWidget *Widget, const FText &Text) {
  TField *Field = Cast<TField>(Widget);
  if (!Field) {
    return false;
  }
  Field->SetText(Text);
  Field->OnTextChanged.Broadcast(Text);
  Field->OnTextCommitted.Broadcast(Text, ETextCommit::OnEnter);
  return true;
}

template <typename TField> bool Read(const UWidget *Widget, FString &OutText) {
  const TField *Field = Cast<TField>(Widget);
  OutText = Field ? Field->GetText().ToString() : OutText;
  return Field != nullptr;
}

// What holds Widget: its panel, or for the top of a user widget's tree that user widget. A user widget in no panel is
// held by nothing: its outer may be the widget that made it, which need not show it.
const UWidget *HolderOf(const UWidget *Widget) {
  const UWidget *Panel = Widget->GetParent();
  return Panel || Widget->IsA<UUserWidget>() ? Panel : Widget->GetTypedOuter<UUserWidget>();
}

bool HoldsAllTheWay(const UWidget *Widget, bool (UWidget::*Is)() const) {
  for (const UWidget *At = Widget; At; At = HolderOf(At)) {
    if (!(At->*Is)()) {
      return false;
    }
  }
  return Widget != nullptr;
}
} // namespace

bool ShownForMcp(const UWidget *Widget) { return HoldsAllTheWay(Widget, &UWidget::IsVisible); }

bool EnabledForMcp(const UWidget *Widget) { return HoldsAllTheWay(Widget, &UWidget::GetIsEnabled); }

bool IsTextFieldForMcp(const UWidget *Widget) {
  return Widget->IsA<UEditableTextBox>() || Widget->IsA<UEditableText>() || Widget->IsA<UMultiLineEditableTextBox>();
}

bool ReadTextFieldForMcp(const UWidget *Widget, FString &OutText) {
  return Read<UEditableTextBox>(Widget, OutText) || Read<UEditableText>(Widget, OutText) ||
         Read<UMultiLineEditableTextBox>(Widget, OutText);
}

bool TypeIntoTextFieldForMcp(UWidget *Widget, const FText &Text) {
  return TypeInto<UEditableTextBox>(Widget, Text) || TypeInto<UEditableText>(Widget, Text) ||
         TypeInto<UMultiLineEditableTextBox>(Widget, Text);
}
