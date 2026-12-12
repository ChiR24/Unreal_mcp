// Copyright (c) 2025 EngineWire Contributors
// compile_ui_theme's Play test (keepPlayTest, McpPlayTests::KeepCompiled): each themed Widget Blueprint put on the
// player's screen, and what the theme says of it judged as the game draws it, once its Construct and any game code
// have run: every text in its role's colour at its type step, every button's normal, hovered and pressed states, and
// every border in theirs (a look drawn by art, which the theme leaves as drawn, is not).
// A widget that a Blueprint restyles at run time, or a designer edit that leaves the theme, fails it.
#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "WidgetBlueprint.h"

namespace McpUiTheme {
namespace {
constexpr int32 MaxFacts = 160;

// Path's R, G and B each within a step of 8-bit sRGB of Color.
void Rgb(const FString &Path, const FLinearColor &Color, TArray<FString> &Out) {
  const TCHAR *const Channels[] = {TEXT("R"), TEXT("G"), TEXT("B")};
  const float Values[] = {Color.R, Color.G, Color.B};
  for (int32 C = 0; C < 3; ++C) {
    Out.Add(FString::Printf(TEXT("inPlay %s.%s in %.5f..%.5f"), *Path, Channels[C], Values[C] - 0.003, Values[C] + 0.003));
  }
}
} // namespace

TArray<FString> PlayFacts(const TArray<UWidgetBlueprint *> &Widgets, TArray<McpPlayTests::FSpawn> &OutSpawns, int32 &OutOmitted) {
  TArray<FString> Out;
  OutOmitted = 0;
  for (UWidgetBlueprint *Widget : Widgets) {
    if (!Widget->WidgetTree || !Widget->GeneratedClass) {
      continue;
    }
    McpPlayTests::FSpawn Spawn;
    Spawn.Class = Widget->GeneratedClass->GetPathName();
    OutSpawns.Add(Spawn);
    const FString Name = Widget->GetName();
    TArray<UWidget *> All;
    Widget->WidgetTree->GetAllWidgets(All);
    for (const UWidget *Each : All) {
      const FString At = Name + TEXT(".") + Each->GetName();
      if (const UTextBlock *Text = Cast<UTextBlock>(Each)) {
        Rgb(At + TEXT(".ColorAndOpacity.SpecifiedColor"), MCP_UTEXTBLOCK_GET_COLOR(Text).GetSpecifiedColor(), Out);
        Out.Add(FString::Printf(TEXT("inPlay %s.Font.Size == %lld"), *At, static_cast<int64>(FMath::RoundToInt(double(McpTextBlockFont(Text).Size)))));
      } else if (const UButton *Button = Cast<UButton>(Each); Button && !ButtonDrawsArt(*Button) && !ButtonDrawsNothing(*Button)) {
        // Each state the theme styles: what the button is drawn in at rest, under the pointer and held down.
        const FButtonStyle& Style = MCP_UBUTTON_GET_STYLE(Button);
        Rgb(At + TEXT(".WidgetStyle.Normal.TintColor.SpecifiedColor"), Style.Normal.TintColor.GetSpecifiedColor(), Out);
        Rgb(At + TEXT(".WidgetStyle.Hovered.TintColor.SpecifiedColor"), Style.Hovered.TintColor.GetSpecifiedColor(), Out);
        Rgb(At + TEXT(".WidgetStyle.Pressed.TintColor.SpecifiedColor"), Style.Pressed.TintColor.GetSpecifiedColor(), Out);
      } else if (const UBorder *Border = Cast<UBorder>(Each); Border && !DrawsArt(Border->Background) && !BorderDrawsNothing(*Border)) {
        Rgb(At + TEXT(".BrushColor"), MCP_UBORDER_GET_BRUSH_COLOR(Border), Out);
      }
    }
  }
  // The play test checks the first MaxFacts; the reply counts the rest (playTestFactsOmitted).
  if (Out.Num() > MaxFacts) {
    OutOmitted = Out.Num() - MaxFacts;
    Out.SetNum(MaxFacts);
  }
  return Out;
}
} // namespace McpUiTheme
