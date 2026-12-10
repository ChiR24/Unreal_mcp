// Copyright (c) 2025 EngineWire Contributors
// What a widget is drawn on, for the theme. Walking up from the widget, the first thing that draws under it decides. At
// each panel its earlier children come first: an Overlay draws every earlier child under a later one; a Canvas Panel
// draws under a child those that come before it in z order and either stretch over the whole canvas or share its point
// anchor with a box that holds its middle. Then the panel's own look. Art (a texture or material brush) gives no colour:
// the theme leaves it as drawn and the render rule reads the text on it. A flat button gives its family's three
// states; an opaque border or picture gives its colour; a look that draws nothing or is see-through is passed over; and
// with nothing found the page (Background) is under it. A flat button's family is the one its rest colour is nearer.
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"

#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"

namespace McpUiTheme {
namespace {
FLinearColor Specified(const FSlateColor &Color) { return Color.IsColorSpecified() ? Color.GetSpecifiedColor() : FLinearColor::White; }

FLinearColor RestTint(const UButton &Button) { return Specified(MCP_UBUTTON_GET_STYLE(&Button).Normal.TintColor) * MCP_UBUTTON_GET_BACKGROUND_COLOR(&Button); }

double OkGap(const FColor &A, const FColor &B) {
  const FLch X = ToLch(A), Y = ToLch(B);
  const double Hx = FMath::DegreesToRadians(X.H), Hy = FMath::DegreesToRadians(Y.H);
  return FMath::Sqrt(FMath::Square(X.L - Y.L) + FMath::Square(X.C * FMath::Cos(Hx) - Y.C * FMath::Cos(Hy)) + FMath::Square(X.C * FMath::Sin(Hx) - Y.C * FMath::Sin(Hy)));
}

// A picture or panel under a text: true when it draws art (Out empty) or an opaque flat colour (Out that colour); a
// hidden one, one that draws nothing and a see-through one are passed over.
bool Draws(const UWidget &Widget, TArray<FColor> &Out) {
  const ESlateVisibility Shown = Widget.GetVisibility();
  FSlateBrush Brush;
  FLinearColor Tint;
  if (Shown == ESlateVisibility::Collapsed || Shown == ESlateVisibility::Hidden) {
    return false;
  }
  if (const UImage *Image = Cast<UImage>(&Widget)) {
    Brush = MCP_UIMAGE_GET_BRUSH(Image);
    Tint = MCP_UIMAGE_GET_COLOR(Image);
  } else if (const UBorder *Border = Cast<UBorder>(&Widget)) {
    Brush = Border->Background;
    Tint = MCP_UBORDER_GET_BRUSH_COLOR(Border);
  } else {
    return false;
  }
  if (Brush.DrawAs == ESlateBrushDrawType::NoDrawType || Tint.A <= 0.f) {
    return false;
  }
  if (DrawsArt(Brush)) {
    Out.Reset();
    return true;
  }
  const FLinearColor Flat = Tint * Specified(Brush.TintColor);
  if (Flat.A < 0.99f) {
    return false;
  }
  Out = {Flat.ToFColor(true)};
  return true;
}

// Whether Below is drawn under Child, both in one Canvas Panel (a box sized by its content is not known here).
bool CanvasUnder(const UCanvasPanelSlot &Below, int32 BelowIndex, const UCanvasPanelSlot &Child, int32 ChildIndex) {
  if (Below.GetZOrder() != Child.GetZOrder() ? Below.GetZOrder() > Child.GetZOrder() : BelowIndex > ChildIndex) {
    return false;
  }
  const FAnchors A = Below.GetAnchors(), B = Child.GetAnchors();
  if (A.Minimum.IsNearlyZero() && A.Maximum.Equals(FVector2D(1.0, 1.0))) {
    return true;
  }
  if (A.Minimum != A.Maximum || A.Minimum != B.Minimum || B.Minimum != B.Maximum || Below.GetAutoSize()) {
    return false;
  }
  const FVector2D Size = Child.GetAutoSize() ? FVector2D::ZeroVector : Child.GetSize();
  const FVector2D Mid = Child.GetPosition() - Child.GetAlignment() * Size + Size * 0.5;
  const FVector2D Min = Below.GetPosition() - Below.GetAlignment() * Below.GetSize(), Max = Min + Below.GetSize();
  return Mid.X >= Min.X && Mid.Y >= Min.Y && Mid.X <= Max.X && Mid.Y <= Max.Y;
}

// What Child's panel draws under it among its other children, the nearest first: true when one draws (see Draws).
bool UnderInPanel(const UWidget &Child, TArray<FColor> &Out) {
  const UPanelWidget *Panel = Child.GetParent();
  const UCanvasPanelSlot *Slot = Cast<UCanvasPanelSlot>(Child.Slot);
  if (!Panel || (!Cast<UOverlay>(Panel) && !Slot)) {
    return false;
  }
  const int32 At = Panel->GetChildIndex(&Child);
  TArray<TPair<int64, const UWidget *>> Below; // draw order, child
  for (int32 I = 0; I < Panel->GetChildrenCount(); ++I) {
    const UWidget *Other = Panel->GetChildAt(I);
    const UCanvasPanelSlot *OtherSlot = Other ? Cast<UCanvasPanelSlot>(Other->Slot) : nullptr;
    if (Other && I != At && (Slot ? OtherSlot && CanvasUnder(*OtherSlot, I, *Slot, At) : I < At)) {
      Below.Add({int64(OtherSlot ? OtherSlot->GetZOrder() : 0) * (int64(1) << 32) + I, Other});
    }
  }
  Below.Sort([](const TPair<int64, const UWidget *> &A, const TPair<int64, const UWidget *> &B) { return A.Key > B.Key; });
  for (const TPair<int64, const UWidget *> &Each : Below) {
    if (Draws(*Each.Value, Out)) {
      return true;
    }
  }
  return false;
}
} // namespace

bool DrawsArt(const FSlateBrush &Brush) { return Brush.DrawAs != ESlateBrushDrawType::NoDrawType && Brush.GetResourceObject() != nullptr; }

bool ButtonDrawsArt(const UButton &Button) {
  const FButtonStyle &Style = MCP_UBUTTON_GET_STYLE(&Button);
  return DrawsArt(Style.Normal) || DrawsArt(Style.Hovered) || DrawsArt(Style.Pressed);
}

bool ButtonDrawsNothing(const UButton &Button) { return MCP_UBUTTON_GET_STYLE(&Button).Normal.DrawAs == ESlateBrushDrawType::NoDrawType || RestTint(Button).A <= 0.f; }

bool BorderDrawsNothing(const UBorder &Border) { return Border.Background.DrawAs == ESlateBrushDrawType::NoDrawType || MCP_UBORDER_GET_BRUSH_COLOR(&Border).A <= 0.f; }

FFamily FamilyOf(const UButton &Button, const FTheme &Theme) {
  const FLinearColor Tint = RestTint(Button);
  const FColor Seen = FMath::Lerp(FLinearColor::FromSRGBColor(Theme[ERole::Background]), Tint, FMath::Clamp(Tint.A, 0.f, 1.f)).ToFColor(true);
  return OkGap(Seen, Theme[ERole::Secondary]) < OkGap(Seen, Theme[ERole::Primary]) ? FFamily{ERole::Secondary, ERole::SecondaryHover, ERole::SecondaryPressed, ERole::Text}
                                                                                    : FFamily{ERole::Primary, ERole::PrimaryHover, ERole::PrimaryPressed, ERole::OnPrimary};
}

FUnder UnderOf(const UWidget &Widget, const FTheme &Theme) {
  FUnder Out;
  for (const UWidget *Child = &Widget, *At = Widget.GetParent(); At; Child = At, At = At->GetParent()) {
    if (UnderInPanel(*Child, Out.Backs)) {
      return Out;
    }
    if (const UButton *Button = Cast<UButton>(At); Button && ButtonDrawsArt(*Button)) {
      return Out;
    } else if (Button && !ButtonDrawsNothing(*Button)) {
      const FFamily Family = FamilyOf(*Button, Theme);
      Out.Button = Button;
      Out.Backs = {Theme[Family.Rest], Theme[Family.Hover], Theme[Family.Pressed]};
      return Out;
    } else if (!Button && Draws(*At, Out.Backs)) {
      return Out;
    }
  }
  Out.Backs = {Theme[ERole::Background]};
  return Out;
}
} // namespace McpUiTheme
