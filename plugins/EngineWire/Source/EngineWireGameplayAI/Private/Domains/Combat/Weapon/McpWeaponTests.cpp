// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Combat/Weapon/McpWeaponRules.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeaponTest, "EngineWire.Combat.Weapon", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The weapon model's known answers: an exact rate at a rate no whole-frame timer gives, bursts, reloads, recoil that
// settles, the flight against the closed form, the zero, and the default gun passing its own rules.
bool FMcpWeaponTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpWeapon;
  FSpec Spec = Defaults();
  Spec.Rpm = 700;
  Spec.Magazine = 1000000;
  FState S = Initial(Spec);
  int32 Shots = 0;
  for (int32 F = 0; F < 3600; ++F) {
    Shots += Step(Spec, {true, false}, S) ? 1 : 0;
  }
  TestEqual(TEXT("700 rpm held for a minute fires 700"), Shots, 700);

  Spec = Defaults();
  Spec.Mode = EMode::Burst;
  S = Initial(Spec);
  Shots = 0;
  for (int32 F = 0; F < 120; ++F) {
    Shots += Step(Spec, {F < 2, false}, S) ? 1 : 0;
  }
  TestEqual(TEXT("one press fires a burst of three"), Shots, 3);

  Spec = Defaults();
  Spec.Magazine = 5;
  S = Initial(Spec);
  for (int32 F = 0; F < 60; ++F) {
    Step(Spec, {true, false}, S);
  }
  TestTrue(TEXT("an empty magazine reloads"), S.Ammo == 0 && S.Reload > 0);
  for (int32 F = 0; F < Spec.ReloadFrames; ++F) {
    Step(Spec, {false, false}, S);
  }
  TestEqual(TEXT("the reload refills it"), S.Ammo, 5);
  TestTrue(TEXT("the recoil has settled"), FMath::Abs(S.RecoilPitch) < 1e-9);
  TestTrue(TEXT("the spread has closed"), FMath::IsNearlyEqual(S.Spread, Spec.SpreadBase));

  Spec = Defaults();
  const double Pitch = 2.0, T = 30 * StepSeconds;
  const TArray<FVector2D> Path = Flight(Spec, Pitch, StepSeconds, 30);
  const double Rad = FMath::DegreesToRadians(Pitch);
  TestTrue(TEXT("with no top speed the flight is the parabola"),
           FMath::Abs(Path.Last().X - Spec.Speed * FMath::Cos(Rad) * T) < 1e-6 && FMath::Abs(Path.Last().Y - (Spec.Speed * FMath::Sin(Rad) * T + 0.5 * Spec.GravityZ * T * T)) < 1e-6);
  Spec.SightHeight = 5;
  double Zero = 0, H = 0;
  TestTrue(TEXT("a zero is found"), ZeroAngle(Spec, Zero));
  TestTrue(TEXT("it crosses the sight line at the zero range"), HeightAt(Spec, Zero, Spec.ZeroRange, H) && FMath::Abs(H - 5.0) < 0.01);
  Spec.Speed = 3000;
  Spec.ZeroRange = 100000;
  TestFalse(TEXT("a slow round cannot reach a kilometre"), ZeroAngle(Spec, Zero));

  Spec = Defaults();
  ZeroAngle(Spec, Spec.Zero);
  FMcpRuleJudge Judge;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  JudgeData(Spec, FBars(), Judge, Out);
  TestEqual(TEXT("the default gun passes its data rules"), Judge.Failed(), 0);
  Spec.KickPitch[3] = 5.0;
  FMcpRuleJudge Kicked;
  JudgeData(Spec, FBars(), Kicked, Out);
  TestTrue(TEXT("a five-degree kick fails recoil"), Kicked.Rules.Contains(TEXT("recoil")) && Kicked.Rules[TEXT("recoil")].Value > 0);
  return true;
}
#endif
