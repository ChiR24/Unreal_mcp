// Copyright (c) 2025 EngineWire Contributors
// audit_ui_theme: a theme Blueprint and the Widget Blueprints it styles. Rules: theme (every pair the theme promises
// meets its contrast, recomputed from the colours stored; the type scale rises step by step; the spacing scale rises);
// conformance (each text at a type step and in a text role's colour, its family's label on a flat button; each button's
// states in its family's roles, each border and progress bar in their roles' colours, unless drawn by art, which the
// theme leaves as drawn, or drawing nothing; each slot
// padding on the spacing scale); contrast (each text's colour against every colour it is drawn on in the tree, 4.5:1
// or the theme's minimum, large text 3:1; a text on art is left to the drawing); render (each
// widget drawn offscreen at each screen size as the game creates it: no text that does not stand out from the pixels
// behind it, none cut off by its box; a drawing the editor cannot make, as without a renderer, leaves it unproven).
#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/PanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Engine/Blueprint.h"
#include "WidgetBlueprint.h"

namespace McpUiTheme {
namespace {
FColor Srgb(const FSlateColor &C) { return C.GetSpecifiedColor().ToFColor(true); }
bool Is(const FColor &A, const FColor &B) { return FMath::Abs(A.R - B.R) <= 1 && FMath::Abs(A.G - B.G) <= 1 && FMath::Abs(A.B - B.B) <= 1; }
bool OnScale(double V, const TArray<double> &Scale) { return Scale.ContainsByPredicate([V](double S) { return FMath::Abs(S - V) < 0.01; }); }

void JudgeTree(const UWidgetBlueprint &Widget, const FSpec &Spec, const FTheme &T, FMcpRuleJudge &Judge, int32 &Texts) {
  TArray<UWidget *> All;
  if (Widget.WidgetTree) {
    Widget.WidgetTree->GetAllWidgets(All);
  }
  const FString Owner = Widget.GetName();
  for (const UWidget *Each : All) {
    const FString Where = Owner + TEXT(".") + Each->GetName();
    if (const UTextBlock *Text = Cast<UTextBlock>(Each)) {
      ++Texts;
      const FSlateFontInfo Font = McpTextBlockFont(Text);
      Judge(TEXT("conformance"), T.TypeScale.Contains(FMath::RoundToInt32(static_cast<float>(Font.Size))) && FMath::IsNearlyEqual(static_cast<float>(Font.Size), FMath::RoundToFloat(static_cast<float>(Font.Size))),
            FString::Printf(TEXT("%s is %.1f pt, off the type scale"), *Where, static_cast<double>(Font.Size)));
      const FSlateColor Slate = MCP_UTEXTBLOCK_GET_COLOR(Text);
      const FColor Color = Slate.IsColorSpecified() ? Srgb(Slate) : FColor(255, 255, 255);
      const FUnder Under = UnderOf(*Text, T);
      const bool bInButton = Under.Button != nullptr;
      // On art a text may keep the dark side too (OnPrimary), as the theme applies it.
      bool bRole = bInButton ? Is(Color, T[FamilyOf(*Under.Button, T).Label]) : Under.Backs.Num() == 0 && Is(Color, T[ERole::OnPrimary]);
      for (const ERole Role : {ERole::Text, ERole::TextMuted, ERole::Accent, ERole::Danger, ERole::Success, ERole::Warning}) {
        bRole = bRole || (!bInButton && Is(Color, T[Role]));
      }
      Judge(TEXT("conformance"), Slate.IsColorSpecified() && bRole, FString::Printf(TEXT("%s is %s, not a %s colour of the theme"), *Where, *Hex(Color), bInButton ? TEXT("button label") : TEXT("text")));
      const bool bLarge = Font.Size >= 18.f || (Font.Size >= 14.f && Font.TypefaceFontName.ToString().Contains(TEXT("Bold")));
      const double Min = bLarge ? FMath::Min(Spec.LargeContrast, Spec.MinContrast) : Spec.MinContrast;
      for (const FColor &Back : Under.Backs) {
        const double Ratio = Contrast(Color, Back);
        Judge(TEXT("contrast"), Ratio + 1e-9 >= Min, FString::Printf(TEXT("%s %s on %s is %.2f:1, below %.2f"), *Where, *Hex(Color), *Hex(Back), Ratio, Min));
      }
    } else if (const UButton *Button = Cast<UButton>(Each); Button && !ButtonDrawsArt(*Button) && !ButtonDrawsNothing(*Button)) {
      const FButtonStyle &S = MCP_UBUTTON_GET_STYLE(Button);
      const FFamily F = FamilyOf(*Button, T);
      Judge(TEXT("conformance"), Is(Srgb(S.Normal.TintColor), T[F.Rest]) && Is(Srgb(S.Hovered.TintColor), T[F.Hover]) && Is(Srgb(S.Pressed.TintColor), T[F.Pressed]) &&
                                     MCP_UBUTTON_GET_BACKGROUND_COLOR(Button).Equals(FLinearColor::White, 1e-3f),
            FString::Printf(TEXT("%s's states are not %s, %s and %s"), *Where, RoleName(F.Rest), RoleName(F.Hover), RoleName(F.Pressed)));
    } else if (const UBorder *Border = Cast<UBorder>(Each); Border && !DrawsArt(Border->Background) && !BorderDrawsNothing(*Border)) {
      Judge(TEXT("conformance"), Is(MCP_UBORDER_GET_BRUSH_COLOR(Border).ToFColor(true), T[ERole::Surface]), FString::Printf(TEXT("%s is not Surface"), *Where));
    } else if (const UProgressBar *Bar = Cast<UProgressBar>(Each); Bar && !DrawsArt(MCP_UPROGRESSBAR_GET_STYLE(Bar).FillImage)) {
      Judge(TEXT("conformance"), Is(MCP_UPROGRESSBAR_GET_FILL_COLOR(Bar).ToFColor(true), T[ERole::Primary]), FString::Printf(TEXT("%s's fill is not Primary"), *Where));
    }
    if (const FMargin *Pad = Each->Slot ? WidgetAuthoringHelpers::FindSlotPadding(Each->Slot) : nullptr) {
      Judge(TEXT("conformance"), OnScale(Pad->Left, T.SpacingScale) && OnScale(Pad->Top, T.SpacingScale) && OnScale(Pad->Right, T.SpacingScale) && OnScale(Pad->Bottom, T.SpacingScale),
            FString::Printf(TEXT("%s's padding (%g, %g, %g, %g) is off the spacing scale"), *Where, Pad->Left, Pad->Top, Pad->Right, Pad->Bottom));
    }
  }
}
} // namespace

TSharedPtr<FJsonObject> Audit(const UBlueprint &Asset, const TArray<UWidgetBlueprint *> &Widgets, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  FSpec Spec;
  FTheme T;
  if (!ReadAsset(Asset, Spec, T)) {
    OutWhy = FString::Printf(TEXT("%s holds no theme: compile_ui_theme writes it"), *Asset.GetName());
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  TArray<FIntPoint> Sizes;
  const TArray<TSharedPtr<FJsonValue>> *SizeJson = nullptr;
  Payload->TryGetArrayField(TEXT("resolutions"), SizeJson);
  if (!McpWidgetAudit::ParseSizes(SizeJson, TEXT("resolutions"), Sizes, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  FMcpRuleJudge Judge;
  for (const FString &Miss : Misses(Spec, T)) {
    Judge(TEXT("theme"), false, Miss);
  }
  Judge(TEXT("theme"), Misses(Spec, T).Num() == 0, FString());
  bool bRises = T.TypeScale.Num() == 7 && T.SpacingScale.Num() > 1;
  for (int32 I = 1; bRises && I < T.TypeScale.Num(); ++I) {
    bRises = T.TypeScale[I] > T.TypeScale[I - 1];
  }
  for (int32 I = 1; bRises && I < T.SpacingScale.Num(); ++I) {
    bRises = T.SpacingScale[I] > T.SpacingScale[I - 1];
  }
  Judge(TEXT("theme"), bRises, TEXT("the type or spacing scale does not rise step by step"));
  int32 Texts = 0, Drawn = 0;
  TArray<FString> Undrawn;
  for (UWidgetBlueprint *Widget : Widgets) {
    JudgeTree(*Widget, Spec, T, Judge, Texts);
    for (const FIntPoint &Size : Sizes) {
      TArray<McpWidgetAudit::FItem> Items;
      TArray<FColor> Pixels;
      WidgetAuthoringHelpers::FMcpTextLayers Layers;
      FString Why;
      const bool bDrew = WidgetAuthoringHelpers::McpDrawWidget(Widget, Size, Pixels, Why, [&Items](UUserWidget &Live, float) { Items = McpWidgetAudit::Collect(Live); }, &Layers);
      if (!bDrew) {
        // Not a fault of the widget (an editor without a renderer draws nothing): the render rule is left unproven.
        Undrawn.AddUnique(FString::Printf(TEXT("%s at %dx%d: %s"), *Widget->GetName(), Size.X, Size.Y, *Why));
        continue;
      }
      TArray<McpWidgetAudit::FFinding> Findings;
      FString RuleError;
      if (!McpWidgetAudit::CheckScreen(Items, Pixels, Size, McpWidgetAudit::FOptions(), Findings, &RuleError, &Layers)) {
        // The widget rule set did not judge (it did not load): the render rule is left unproven, as for an undrawn widget.
        Undrawn.AddUnique(FString::Printf(TEXT("%s at %dx%d: %s"), *Widget->GetName(), Size.X, Size.Y, *RuleError));
        continue;
      }
      for (const McpWidgetAudit::FFinding &F : Findings) {
        if (F.Kind == TEXT("low_contrast") || F.Kind == TEXT("clipped_text")) {
          Judge(TEXT("render"), false, FString::Printf(TEXT("%s at %dx%d: %s %s, %s"), *Widget->GetName(), Size.X, Size.Y, *F.Kind, *F.Widget, *F.Detail));
        }
      }
      Judge(TEXT("render"), true, FString());
      ++Drawn;
    }
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Undrawn.Num() > 0 ? TEXT("unproven") : TEXT("pass"));
  Out->SetNumberField(TEXT("widgets"), Widgets.Num());
  Out->SetNumberField(TEXT("texts"), Texts);
  Out->SetNumberField(TEXT("drawings"), Drawn);
  if (Undrawn.Num() > 0) {
    TArray<TSharedPtr<FJsonValue>> Why;
    for (const FString &Each : Undrawn) {
      Why.Add(MakeShared<FJsonValueString>(Each));
    }
    Out->SetArrayField(TEXT("undrawn"), Why);
  }
  Out->SetObjectField(TEXT("theme"), ThemeJson(Spec, T));
  Judge.WriteInto(Out, {TEXT("theme"), TEXT("conformance"), TEXT("contrast"), TEXT("render")});
  return Out;
}
} // namespace McpUiTheme
