// Copyright (c) 2025 EngineWire Contributors

#include "Domains/WidgetAuthoring/Theme/McpUiTheme.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUiThemeTest, "EngineWire.Widget.UiTheme", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The colour science's known answers, then themes solved over several primaries in both modes: every pair meets its
// contrast, each colour keeps its hue, the scales rise, and a request that cannot be met is refused by name.
bool FMcpUiThemeTest::RunTest(const FString &) {
  using namespace McpUiTheme;
  TestTrue(TEXT("black on white is 21:1"), FMath::IsNearlyEqual(Contrast(FColor::Black, FColor::White), 21.0, 1e-6));
  TestTrue(TEXT("#767676 on white is 4.54:1"), FMath::IsNearlyEqual(Contrast(FColor(0x76, 0x76, 0x76), FColor::White), 4.54, 0.01));
  const FLch White = ToLch(FColor::White), Red = ToLch(FColor(255, 0, 0));
  TestTrue(TEXT("white is OKLCH L 1, no chroma"), FMath::IsNearlyEqual(White.L, 1.0, 1e-4) && White.C < 1e-4);
  TestTrue(TEXT("sRGB red is OKLCH (0.628, 0.258, 29.2)"), FMath::IsNearlyEqual(Red.L, 0.628, 1e-3) && FMath::IsNearlyEqual(Red.C, 0.2577, 1e-3) && FMath::IsNearlyEqual(Red.H, 29.23, 0.05));
  for (const FColor &C : {FColor(0x3B, 0x82, 0xF6), FColor(0xE4, 0x57, 0x2E), FColor(0x12, 0x34, 0x56)}) {
    const FColor Back = ToSrgb(ToLch(C));
    TestTrue(*FString::Printf(TEXT("%s round-trips through OKLCH"), *Hex(C)), FMath::Abs(Back.R - C.R) <= 1 && FMath::Abs(Back.G - C.G) <= 1 && FMath::Abs(Back.B - C.B) <= 1);
  }
  const FLch Wild{0.7, 0.4, 145};
  const FLch Mapped = ToLch(ToSrgb(Wild));
  TestTrue(TEXT("out of gamut keeps its lightness and hue, loses chroma"), FMath::Abs(Mapped.L - 0.7) < 0.01 && FMath::Abs(Mapped.H - 145) < 2 && Mapped.C < 0.4);
  FColor Parsed;
  TestTrue(TEXT("#3b82f6 parses"), ParseHex(TEXT("#3b82f6"), Parsed) && Parsed == FColor(0x3B, 0x82, 0xF6));
  TestFalse(TEXT("#3b82 is refused"), ParseHex(TEXT("#3b82"), Parsed));

  for (const TCHAR *Primary : {TEXT("#3B82F6"), TEXT("#E4572E"), TEXT("#22C55E"), TEXT("#FACC15"), TEXT("#7C3AED")}) {
    for (const TCHAR *Mode : {TEXT("dark"), TEXT("light")}) {
      const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
      Ask->SetStringField(TEXT("primaryColor"), Primary);
      Ask->SetStringField(TEXT("mode"), Mode);
      FSpec Spec;
      FTheme T;
      FString Why;
      const FString Name = FString::Printf(TEXT("%s %s"), Primary, Mode);
      if (!TestTrue(*(Name + TEXT(" reads")), ReadSpec(Ask, Spec, Why)) || !TestTrue(*(Name + TEXT(" solves: ") + Why), Solve(Spec, T, Why))) {
        continue;
      }
      TestEqual(*(Name + TEXT(" misses nothing")), Misses(Spec, T).Num(), 0);
      TestTrue(*(Name + TEXT(" is dark or light as asked")), (ToLch(T[ERole::Background]).L < 0.5) == (FString(Mode) == TEXT("dark")));
      const FLch Want = ToLch(Spec.Primary), Got = ToLch(T[ERole::Primary]);
      TestTrue(*(Name + TEXT(" Primary keeps its hue")), FMath::Abs(FMath::Fmod(Want.H - Got.H + 540.0, 360.0) - 180.0) < 6.0);
      for (const FPair &P : Pairs(Spec, T.bBodyAchieved)) {
        TestTrue(*FString::Printf(TEXT("%s %s on %s"), *Name, RoleName(P.Fore), RoleName(P.Back)), Contrast(T[P.Fore], T[P.Back]) + 1e-9 >= P.Min);
      }
      bool bRises = T.TypeScale.Num() == 7 && T.TypeScale[0] >= Spec.MinFont && T.TypeScale[2] == FMath::RoundToInt32(Spec.BaseFont);
      for (int32 I = 1; I < T.TypeScale.Num(); ++I) {
        bRises = bRises && T.TypeScale[I] > T.TypeScale[I - 1];
      }
      TestTrue(*(Name + TEXT(" type scale rises from Body at the base size")), bRises);
      TestTrue(*(Name + TEXT(" spacing is the unit's multiples")), T.SpacingScale.Num() == 9 && T.SpacingScale[2] == Spec.Spacing && T.SpacingScale.Last() == Spec.Spacing * 8);
    }
  }

  const TSharedPtr<FJsonObject> Cramped = MakeShared<FJsonObject>();
  Cramped->SetNumberField(TEXT("baseFontSize"), 12);
  Cramped->SetNumberField(TEXT("scaleRatio"), 1.05);
  Cramped->SetNumberField(TEXT("minFontSize"), 12);
  FSpec Spec;
  FTheme T;
  FString Why;
  TestTrue(TEXT("a cramped type scale still solves"), ReadSpec(Cramped, Spec, Why) && Solve(Spec, T, Why));
  TestTrue(TEXT("its steps stay whole points over the floor, rising by one"), T.TypeScale.Num() == 7 && T.TypeScale[0] == 12 && T.TypeScale[6] == 18);
  TestEqual(TEXT("140 pt snaps to Display"), SizeStep(140, T.TypeScale), 6);
  TestEqual(TEXT("1 pt snaps to Caption"), SizeStep(1, T.TypeScale), 0);

  const TSharedPtr<FJsonObject> Grey = MakeShared<FJsonObject>();
  Grey->SetStringField(TEXT("backgroundColor"), TEXT("#777777"));
  Grey->SetNumberField(TEXT("minContrast"), 7);
  TestTrue(TEXT("a mid-grey page reads"), ReadSpec(Grey, Spec, Why));
  TestFalse(TEXT("no text holds 7:1 on a mid-grey page"), Solve(Spec, T, Why));
  TestTrue(TEXT("the refusal names the pair"), Why.StartsWith(TEXT("Text cannot reach 7.00:1")));
  const TSharedPtr<FJsonObject> Bad = MakeShared<FJsonObject>();
  Bad->SetNumberField(TEXT("minContrast"), 22);
  TestFalse(TEXT("minContrast over 21 is refused"), ReadSpec(Bad, Spec, Why));
  Bad->SetStringField(TEXT("primaryColor"), TEXT("blue"));
  TestFalse(TEXT("a named colour is refused"), ReadSpec(Bad, Spec, Why));
  return true;
}
#endif
