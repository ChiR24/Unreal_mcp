// Copyright (c) 2025 EngineWire Contributors
// The theme applied to a Widget Blueprint's tree. Text: its size to the nearest step of the type scale (by ratio), its
// colour to its role (OnPrimary inside a button; a coloured text to the status colour nearest its hue; a grey one to
// Text or TextMuted, whichever its lightness is nearer). Buttons: their four states to Primary, PrimaryHover,
// PrimaryPressed and Surface (disabled), untinted otherwise. Borders to Surface. Progress bars: fill Primary, track
// Surface. Slot padding to the nearest step of the spacing scale.
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Layout/McpWidgetSlotAlignment.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/PanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "WidgetBlueprint.h"

namespace McpUiTheme {
namespace {
FLinearColor Lin(const FColor &C) { return FLinearColor::FromSRGBColor(C); }

double Snap(double Value, const TArray<double> &Scale) {
  double Best = Value, Gap = TNumericLimits<double>::Max();
  for (const double S : Scale) {
    if (FMath::Abs(S - Value) < Gap) {
      Gap = FMath::Abs(S - Value);
      Best = S;
    }
  }
  return Best;
}

double HueGap(double A, double B) { return FMath::Abs(FMath::Fmod(A - B + 540.0, 360.0) - 180.0); }
} // namespace

const UButton *ButtonOf(const UWidget &Widget) {
  for (const UWidget *At = Widget.GetParent(); At; At = At->GetParent()) {
    if (const UButton *Button = Cast<UButton>(At)) {
      return Button;
    }
  }
  return nullptr;
}

TArray<FColor> BacksOf(const UWidget &Widget, const FTheme &Theme) {
  for (const UWidget *At = Widget.GetParent(); At; At = At->GetParent()) {
    if (Cast<UButton>(At)) {
      return {Theme[ERole::Primary], Theme[ERole::PrimaryHover], Theme[ERole::PrimaryPressed]};
    }
    if (const UBorder *Border = Cast<UBorder>(At)) {
      if (MCP_UBORDER_GET_BRUSH_COLOR(Border).A >= 0.99f) {
        return {MCP_UBORDER_GET_BRUSH_COLOR(Border).ToFColor(true)};
      }
    }
  }
  return {Theme[ERole::Background]};
}

int32 SizeStep(double Points, const TArray<int32> &Scale) {
  int32 Best = 0;
  for (int32 I = 1; I < Scale.Num(); ++I) {
    Best = FMath::Abs(FMath::Loge(Points / Scale[I])) < FMath::Abs(FMath::Loge(Points / Scale[Best])) ? I : Best;
  }
  return Best;
}

ERole TextRole(const UTextBlock &Text, const FTheme &Theme) {
  if (ButtonOf(Text)) {
    return ERole::OnPrimary;
  }
  const FSlateColor Slate = MCP_UTEXTBLOCK_GET_COLOR(&Text);
  const FLch Was = ToLch(Slate.IsColorSpecified() ? Slate.GetSpecifiedColor().ToFColor(true) : Theme[ERole::Text]);
  if (Was.C > 0.06) {
    ERole Best = ERole::Accent;
    for (const ERole Role : {ERole::Danger, ERole::Success, ERole::Warning}) {
      Best = HueGap(Was.H, ToLch(Theme[Role]).H) < HueGap(Was.H, ToLch(Theme[Best]).H) ? Role : Best;
    }
    return Best;
  }
  return FMath::Abs(Was.L - ToLch(Theme[ERole::Text]).L) <= FMath::Abs(Was.L - ToLch(Theme[ERole::TextMuted]).L) ? ERole::Text : ERole::TextMuted;
}

void Apply(UWidgetBlueprint &Widget, const FTheme &Theme, const TSharedPtr<FJsonObject> &Report) {
  int32 Texts = 0, Sized = 0, Buttons = 0, Borders = 0, Bars = 0, Paddings = 0;
  TArray<UWidget *> All;
  if (Widget.WidgetTree) {
    Widget.WidgetTree->GetAllWidgets(All);
  }
  Widget.Modify();
  for (UWidget *Each : All) {
    Each->Modify();
    if (UTextBlock *Text = Cast<UTextBlock>(Each)) {
      FSlateFontInfo Font = McpTextBlockFont(Text);
      const int32 Size = Theme.TypeScale[SizeStep(FMath::Max(Font.Size, 1.f), Theme.TypeScale)];
      Sized += Font.Size != Size ? 1 : 0;
      Font.Size = Size;
      Text->SetFont(Font);
      Text->SetColorAndOpacity(FSlateColor(Lin(Theme[TextRole(*Text, Theme)])));
      ++Texts;
    } else if (UButton *Button = Cast<UButton>(Each)) {
      FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
      Style.Normal.TintColor = FSlateColor(Lin(Theme[ERole::Primary]));
      Style.Hovered.TintColor = FSlateColor(Lin(Theme[ERole::PrimaryHover]));
      Style.Pressed.TintColor = FSlateColor(Lin(Theme[ERole::PrimaryPressed]));
      Style.Disabled.TintColor = FSlateColor(Lin(Theme[ERole::Surface]));
      Button->SetStyle(Style);
      Button->SetBackgroundColor(FLinearColor::White);
      Button->SetColorAndOpacity(FLinearColor::White);
      ++Buttons;
    } else if (UBorder *Border = Cast<UBorder>(Each)) {
      Border->SetBrushColor(Lin(Theme[ERole::Surface]));
      ++Borders;
    } else if (UProgressBar *Bar = Cast<UProgressBar>(Each)) {
      FProgressBarStyle Style = MCP_UPROGRESSBAR_GET_STYLE(Bar);
      Style.BackgroundImage.TintColor = FSlateColor(Lin(Theme[ERole::Surface]));
      MCP_UPROGRESSBAR_SET_STYLE(Bar, Style);
      Bar->SetFillColorAndOpacity(Lin(Theme[ERole::Primary]));
      ++Bars;
    }
    if (FMargin *Pad = Each->Slot ? WidgetAuthoringHelpers::FindSlotPadding(Each->Slot) : nullptr) {
      const FMargin Was = *Pad;
      *Pad = FMargin(Snap(Was.Left, Theme.SpacingScale), Snap(Was.Top, Theme.SpacingScale), Snap(Was.Right, Theme.SpacingScale), Snap(Was.Bottom, Theme.SpacingScale));
      Paddings += *Pad == Was ? 0 : 1;
      McpWidgetSlotAlignment::NotifySlotChanged(Each->Slot, TEXT("Padding"));
      Each->Slot->SynchronizeProperties();
    }
  }
  const TPair<const TCHAR *, int32> Counts[] = {{TEXT("texts"), Texts}, {TEXT("textsResized"), Sized}, {TEXT("buttons"), Buttons}, {TEXT("borders"), Borders},
                                                {TEXT("progressBars"), Bars}, {TEXT("paddingsSnapped"), Paddings}};
  for (const TPair<const TCHAR *, int32> &Each : Counts) {
    Report->SetNumberField(Each.Key, Each.Value);
  }
}
} // namespace McpUiTheme
