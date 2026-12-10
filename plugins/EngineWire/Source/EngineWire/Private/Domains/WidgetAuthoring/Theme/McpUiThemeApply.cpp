// Copyright (c) 2025 EngineWire Contributors
// The theme applied to a Widget Blueprint's tree. Text: its size to the nearest step of the type scale (by ratio), but
// a one-line text whose layout fixes its room (a fixed Canvas Panel box, its own or one it sits in through boxes that
// pass their room on) and that held its line there is not grown out of it (measured as its block measures
// itself): it takes the step below instead (textsHeldInBox), so the theme does not break a layout it was given. Its
// colour to its role (on a flat button its family's label; a coloured text to the status colour nearest its hue; a
// grey one to Text or TextMuted, whichever its lightness is nearer; on art, OnPrimary first when its lightness is
// nearer that than Text, so ink on a light button stays ink). Buttons: their rest, hover and pressed states to their
// family (Primary or Secondary, the one nearer the button's own colour) and Surface (disabled), untinted otherwise.
// Borders to Surface, at their own opacity. Progress bars: fill Primary, track Surface. Slot padding to the nearest
// step of the spacing scale. A look drawn by art (a texture or material brush) keeps its art: a tint would multiply
// it, so a gold button tinted Primary turned brown; a border or button that draws nothing stays a layout widget.
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Layout/McpWidgetSlotAlignment.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/BorderSlot.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBoxSlot.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/PanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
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

// A struct property read by reflection: a member in 5.0, behind a getter later, the property the same in every 5.x.
template <typename T> const T *Reflected(const UObject &Object, const TCHAR *Name) {
  const FStructProperty *P = CastField<FStructProperty>(Object.GetClass()->FindPropertyByName(Name));
  return P && P->Struct == TBaseStructure<T>::Get() ? P->ContainerPtrToValuePtr<T>(&Object) : nullptr;
}

// What a text asks for at Points, as STextBlock measures one line: the font's measure, twice the outline across and
// once down, the shadow offset, and the margin.
FVector2D Asks(const UTextBlock &Text, FSlateFontInfo Font, float Points) {
  Font.Size = Points;
  FVector2D Size = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text.GetText(), Font);
  Size += FVector2D(Font.OutlineSettings.OutlineSize * 2.0, Font.OutlineSettings.OutlineSize);
  if (const FVector2D *Shadow = Reflected<FVector2D>(Text, TEXT("ShadowOffset"))) {
    Size += *Shadow;
  }
  if (const FMargin *Margin = Reflected<FMargin>(Text, TEXT("Margin"))) {
    Size += FVector2D(Margin->Left + Margin->Right, Margin->Top + Margin->Bottom);
  }
  return Size;
}

// The room a text's layout fixes, across and down: up through the boxes that pass their room to their content (a
// Border, Button, Overlay or Size Box both ways, a Horizontal Box down, a Vertical Box across), less the padding on the
// way (slot padding, and a button's own), to a Canvas Panel box of a fixed size on one point anchor. An axis a box on
// the way sizes to its content is left free (negative). False when no such box holds it.
bool Room(const UTextBlock &Text, FVector2D &Out) {
  FVector2D Pad(0.0, 0.0);
  bool bAcross = true, bDown = true;
  for (const UWidget *Child = &Text; Child && Child->Slot && (bAcross || bDown); Child = Child->GetParent()) {
    UPanelSlot *Slot = Child->Slot;
    if (const UCanvasPanelSlot *Canvas = Cast<UCanvasPanelSlot>(Slot)) {
      const FAnchors Anchors = Canvas->GetAnchors();
      const FVector2D Size = Canvas->GetSize() - Pad;
      Out = FVector2D(bAcross ? Size.X : -1.0, bDown ? Size.Y : -1.0);
      return !Canvas->GetAutoSize() && Anchors.Minimum == Anchors.Maximum;
    }
    const bool bRow = Slot->IsA<UHorizontalBoxSlot>(), bColumn = Slot->IsA<UVerticalBoxSlot>();
    if (!bRow && !bColumn && !Slot->IsA<UBorderSlot>() && !Slot->IsA<UButtonSlot>() && !Slot->IsA<UOverlaySlot>() && !Slot->IsA<USizeBoxSlot>()) {
      return false;
    }
    bAcross = bAcross && !bRow;
    bDown = bDown && !bColumn;
    const FMargin *Margin = WidgetAuthoringHelpers::FindSlotPadding(Slot);
    const UButton *Button = Cast<UButton>(Child->GetParent());
    const FMargin Own = Button ? MCP_UBUTTON_GET_STYLE(Button).NormalPadding : FMargin(0.f);
    Pad += FVector2D(Own.Left + Own.Right + (Margin ? Margin->Left + Margin->Right : 0.0), Own.Top + Own.Bottom + (Margin ? Margin->Top + Margin->Bottom : 0.0));
  }
  return false;
}

// The step a text takes: the nearest; but a one-line text that held its line in the room its layout fixes, and would
// not hold a larger nearest step, takes the step below (every step under its size fits).
int32 StepFor(const UTextBlock &Text, const FSlateFontInfo &Font, const TArray<int32> &Scale, bool &bHeld) {
  const int32 Near = SizeStep(FMath::Max(Font.Size, 1.f), Scale);
  FVector2D Box;
  bHeld = false;
  if (Near == 0 || Scale[Near] <= Font.Size || Text.GetAutoWrapText() || !FSlateApplication::IsInitialized() || !Room(Text, Box)) {
    return Near;
  }
  const auto Fits = [&](float Points) {
    const FVector2D Need = Asks(Text, Font, Points);
    return (Box.X < 0.0 || Need.X <= Box.X + 1.0) && (Box.Y < 0.0 || Need.Y <= Box.Y + 1.0);
  };
  bHeld = Fits(Font.Size) && !Fits(float(Scale[Near]));
  return bHeld ? Near - 1 : Near;
}
} // namespace

int32 SizeStep(double Points, const TArray<int32> &Scale) {
  int32 Best = 0;
  for (int32 I = 1; I < Scale.Num(); ++I) {
    Best = FMath::Abs(FMath::Loge(Points / Scale[I])) < FMath::Abs(FMath::Loge(Points / Scale[Best])) ? I : Best;
  }
  return Best;
}

ERole TextRole(const UTextBlock &Text, const FTheme &Theme) {
  const FUnder Under = UnderOf(Text, Theme);
  if (Under.Button) {
    return FamilyOf(*Under.Button, Theme).Label;
  }
  const FSlateColor Slate = MCP_UTEXTBLOCK_GET_COLOR(&Text);
  const FLch Was = ToLch(Slate.IsColorSpecified() ? Slate.GetSpecifiedColor().ToFColor(true) : Theme[ERole::Text]);
  // On art the text keeps its side of the art first: ink on a light button is OnPrimary when that is the theme's dark
  // text (the light text roles of a dark page would wash it out), whatever tint the ink has.
  if (Under.Backs.Num() == 0 && FMath::Abs(Was.L - ToLch(Theme[ERole::OnPrimary]).L) < FMath::Abs(Was.L - ToLch(Theme[ERole::Text]).L)) {
    return ERole::OnPrimary;
  }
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
  int32 Texts = 0, Sized = 0, Held = 0, Buttons = 0, Secondary = 0, Borders = 0, Bars = 0, Paddings = 0, Art = 0;
  TArray<UWidget *> All;
  if (Widget.WidgetTree) {
    Widget.WidgetTree->GetAllWidgets(All);
  }
  Widget.Modify();
  for (UWidget *Each : All) {
    Each->Modify();
    // Padding first: a text's room is measured with the padding it will have.
    if (FMargin *Pad = Each->Slot ? WidgetAuthoringHelpers::FindSlotPadding(Each->Slot) : nullptr) {
      const FMargin Was = *Pad;
      *Pad = FMargin(Snap(Was.Left, Theme.SpacingScale), Snap(Was.Top, Theme.SpacingScale), Snap(Was.Right, Theme.SpacingScale), Snap(Was.Bottom, Theme.SpacingScale));
      Paddings += *Pad == Was ? 0 : 1;
      McpWidgetSlotAlignment::NotifySlotChanged(Each->Slot, TEXT("Padding"));
      Each->Slot->SynchronizeProperties();
    }
    if (UTextBlock *Text = Cast<UTextBlock>(Each)) {
      FSlateFontInfo Font = McpTextBlockFont(Text);
      bool bHeld = false;
      const int32 Size = Theme.TypeScale[StepFor(*Text, Font, Theme.TypeScale, bHeld)];
      Sized += Font.Size != Size ? 1 : 0;
      Held += bHeld ? 1 : 0;
      Font.Size = Size;
      Text->SetFont(Font);
      Text->SetColorAndOpacity(FSlateColor(Lin(Theme[TextRole(*Text, Theme)])));
      ++Texts;
    } else if (UButton *Button = Cast<UButton>(Each); Button && ButtonDrawsArt(*Button)) {
      ++Art;
    } else if (Button && !ButtonDrawsNothing(*Button)) {
      const FFamily Family = FamilyOf(*Button, Theme);
      FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
      Style.Normal.TintColor = FSlateColor(Lin(Theme[Family.Rest]));
      Style.Hovered.TintColor = FSlateColor(Lin(Theme[Family.Hover]));
      Style.Pressed.TintColor = FSlateColor(Lin(Theme[Family.Pressed]));
      Style.Disabled.TintColor = FSlateColor(Lin(Theme[ERole::Surface]));
      Button->SetStyle(Style);
      Button->SetBackgroundColor(FLinearColor::White);
      Button->SetColorAndOpacity(FLinearColor::White);
      ++Buttons;
      Secondary += Family.Rest == ERole::Secondary ? 1 : 0;
    } else if (UBorder *Border = Cast<UBorder>(Each); Border && DrawsArt(Border->Background)) {
      ++Art;
    } else if (Border && !BorderDrawsNothing(*Border)) {
      FLinearColor Color = Lin(Theme[ERole::Surface]);
      Color.A = MCP_UBORDER_GET_BRUSH_COLOR(Border).A; // a glass panel stays glass
      Border->SetBrushColor(Color);
      ++Borders;
    } else if (UProgressBar *Bar = Cast<UProgressBar>(Each)) {
      FProgressBarStyle Style = MCP_UPROGRESSBAR_GET_STYLE(Bar);
      const bool bArtTrack = DrawsArt(Style.BackgroundImage), bArtFill = DrawsArt(Style.FillImage);
      if (!bArtTrack) {
        Style.BackgroundImage.TintColor = FSlateColor(Lin(Theme[ERole::Surface]));
        MCP_UPROGRESSBAR_SET_STYLE(Bar, Style);
      }
      if (!bArtFill) {
        Bar->SetFillColorAndOpacity(Lin(Theme[ERole::Primary]));
      }
      Art += bArtTrack || bArtFill ? 1 : 0;
      Bars += bArtTrack && bArtFill ? 0 : 1;
    }
  }
  const TPair<const TCHAR *, int32> Counts[] = {{TEXT("texts"), Texts}, {TEXT("textsResized"), Sized}, {TEXT("textsHeldInBox"), Held}, {TEXT("buttons"), Buttons}, {TEXT("secondaryButtons"), Secondary}, {TEXT("borders"), Borders},
                                                {TEXT("progressBars"), Bars}, {TEXT("paddingsSnapped"), Paddings}, {TEXT("keptArt"), Art}};
  for (const TPair<const TCHAR *, int32> &Each : Counts) {
    Report->SetNumberField(Each.Key, Each.Value);
  }
}
} // namespace McpUiTheme
