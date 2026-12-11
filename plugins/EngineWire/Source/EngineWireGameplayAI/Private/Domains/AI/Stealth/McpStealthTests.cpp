// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Stealth/McpStealth.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpStealthTest, "EngineWire.AI.Stealth", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpStealthTest::RunTest(const FString &) {
  using namespace McpStealth;
  FSpec Spec;
  // Sight: full near and in focus, half at mid range, the edge factor, crouched, nothing behind or blocked.
  const FVector At(0, 0, 0);
  const FVector Eye(0, 0, Spec.EyeHeight);
  TestEqual(TEXT("near, in focus"), Sight(Spec, At, 0, Eye + FVector(300, 0, 0), false, true), 1.0);
  TestTrue(TEXT("halfway to far"), FMath::IsNearlyEqual(Sight(Spec, At, 0, Eye + FVector((Spec.Near + Spec.Far) / 2, 0, 0), false, true), 0.5, 1e-9));
  const FVector Edge = Eye + FRotator(0, 50, 0).Vector() * 300;
  TestTrue(TEXT("between focus and peripheral"), FMath::IsNearlyEqual(Sight(Spec, At, 0, Edge, false, true), Spec.PeripheralFactor, 1e-9));
  TestTrue(TEXT("crouched"), FMath::IsNearlyEqual(Sight(Spec, At, 0, Eye + FVector(300, 0, 0), true, true), Spec.CrouchFactor, 1e-9));
  TestEqual(TEXT("behind"), Sight(Spec, At, 0, Eye - FVector(300, 0, 0), false, true), 0.0);
  TestEqual(TEXT("past far"), Sight(Spec, At, 0, Eye + FVector(Spec.Far + 1, 0, 0), false, true), 0.0);
  TestEqual(TEXT("blocked"), Sight(Spec, At, 0, Eye + FVector(300, 0, 0), false, false), 0.0);

  // Alertness: full sight alerts in AlertAt / Gain seconds; unseen it holds for the forget time, then falls through
  // searching to unaware.
  FState S;
  int32 Steps = 0;
  while (S.State != EState::Alerted && Steps < 1000) {
    Step(Spec, 1.0, 0.0, StepSeconds, S);
    ++Steps;
  }
  TestEqual(TEXT("alerted after AlertAt / Gain"), Steps, static_cast<int32>(FMath::CeilToInt(Spec.AlertAt / Spec.Gain / StepSeconds - 1e-9)));
  for (int32 K = 0; K < Spec.ForgetSteps(); ++K) {
    Step(Spec, 0.0, 0.0, StepSeconds, S);
  }
  TestEqual(TEXT("held while remembered"), S.Alertness, Spec.AlertAt);
  int32 Searching = 0;
  while (S.State != EState::Unaware && Searching < 10000) {
    Step(Spec, 0.0, 0.0, StepSeconds, S);
    Searching += S.State == EState::Searching ? 1 : 0;
  }
  TestTrue(TEXT("searched before forgetting"), Searching > 0);
  TestEqual(TEXT("forgotten"), S.Alertness, 0.0);
  FState Glimpse;
  Step(Spec, 0.6, 0.0, StepSeconds, Glimpse);
  TestEqual(TEXT("a glimpse is not yet suspicion"), Glimpse.State, EState::Unaware);
  for (int32 K = 0; K < 8; ++K) {
    Step(Spec, 0.6, 0.0, StepSeconds, Glimpse);
  }
  TestEqual(TEXT("a look is"), Glimpse.State, EState::Suspicious);

  // Sound alone: alertness up to the cap and no further, suspicious but never alerted.
  FState Ear;
  for (int32 K = 0; K < 1000; ++K) {
    Step(Spec, 0.0, 1.0, StepSeconds, Ear);
  }
  TestEqual(TEXT("sound stops at its cap"), Ear.Alertness, Spec.HearCap);
  TestEqual(TEXT("heard, not seen: suspicious"), Ear.State, EState::Suspicious);
  Step(Spec, 1.0, 1.0, StepSeconds, Ear);
  TestTrue(TEXT("sight takes it on past the cap"), Ear.Alertness > Spec.HearCap);

  // Light: none at or below darkLux (darkFactor), in full from litLux, the log between.
  TestEqual(TEXT("dark"), LitFactor(Spec, 0.0), Spec.DarkFactor);
  TestEqual(TEXT("lit"), LitFactor(Spec, Spec.LitLux * 2), 1.0);
  TestTrue(TEXT("halfway in log"), FMath::IsNearlyEqual(LitFactor(Spec, FMath::Sqrt(Spec.DarkLux * Spec.LitLux)), 0.5, 1e-9));
  FSpec Blind = Spec;
  Blind.bLight = false;
  TestEqual(TEXT("not light-aware: always in full"), LitFactor(Blind, 0.0), 1.0);
  // The body's light points: evenly from BodySpan of the half height below the centre to as far above; one: the centre.
  const FVector Centre(10, 20, 88);
  TestTrue(TEXT("body: lowest point"), BodyPoint(Spec, Centre, 88, 0).Equals(FVector(10, 20, 88 - 0.8 * 88), 1e-9));
  TestTrue(TEXT("body: middle point is the centre"), BodyPoint(Spec, Centre, 88, 1).Equals(Centre, 1e-9));
  TestTrue(TEXT("body: highest point"), BodyPoint(Spec, Centre, 88, 2).Equals(FVector(10, 20, 88 + 0.8 * 88), 1e-9));
  TestTrue(TEXT("body: not a Character, every point the centre"), BodyPoint(Spec, Centre, 0, 2).Equals(Centre, 1e-9));
  FSpec One = Spec;
  One.LightSamples = 1;
  TestTrue(TEXT("body: one point is the centre"), BodyPoint(One, Centre, 88, 0).Equals(Centre, 1e-9));

  // Hearing: running at stepSpeed is stepLoudness; half as fast 6 dB less; crouched less again; standing still silent.
  TestEqual(TEXT("run"), StepLevel(Spec, Spec.StepSpeed, false, 0.0), Spec.StepDb);
  TestTrue(TEXT("half speed"), FMath::IsNearlyEqual(StepLevel(Spec, Spec.StepSpeed / 2, false, 0.0), Spec.StepDb - 20.0 * Log10(2.0), 1e-9));
  TestTrue(TEXT("crouched, on a loud floor"), FMath::IsNearlyEqual(StepLevel(Spec, Spec.StepSpeed, true, 6.0), Spec.StepDb + Spec.CrouchDb + 6.0, 1e-9));
  TestEqual(TEXT("still"), StepLevel(Spec, 0.0, false, 0.0), Silent);
  // Footfalls: one each stride walked, the rest carried over, standing in all for the time walked; none going quietly.
  FState Walk;
  int32 Falls = 0;
  double For = 0.0, Total = 0.0;
  for (int32 K = 0; K < 10; ++K) {
    Falls += Footfalls(Spec, 600.0, Walk, For);
    Total += For;
  }
  TestEqual(TEXT("a second at 600 cm/s with a 75 cm stride: 8 footfalls"), Falls, 8);
  TestTrue(TEXT("standing for that second"), FMath::IsNearlyEqual(Total, 1.0, 1e-9));
  TestEqual(TEXT("quiet: none"), Footfalls(Spec, Spec.QuietSpeed, Walk, For), 0);
  TestEqual(TEXT("quiet: the stride kept"), Walk.Walked, 0.0);
  TestEqual(TEXT("at the threshold: nothing"), Hearing(Spec, Spec.HearAt), 0.0);
  TestEqual(TEXT("a span above: in full"), Hearing(Spec, Spec.HearAt + Spec.HearSpan), 1.0);

  // Patrol: a square of 1000 cm legs at 100 cm/s with 2 s waits: 48 s a loop.
  Spec.Route = {FVector(0, 0, 0), FVector(1000, 0, 0), FVector(1000, 1000, 0), FVector(0, 1000, 0)};
  Spec.Speed = 100;
  Spec.Wait = 2;
  Spec.GroundOffset = 0;
  FVector P;
  double Yaw = 0;
  TestTrue(TEXT("patrols"), Pose(Spec, 1, FVector::ZeroVector, 0, P, Yaw));
  TestTrue(TEXT("waits at the first point"), P.Equals(FVector::ZeroVector));
  TestTrue(TEXT("scans while waiting"), FMath::IsNearlyEqual(Yaw, Spec.ScanAngle * FMath::Sin(UE_DOUBLE_PI), 1e-6));
  Pose(Spec, 7, FVector::ZeroVector, 0, P, Yaw);
  TestTrue(TEXT("halfway down the first leg"), P.Equals(FVector(500, 0, 0), 1e-6) && FMath::IsNearlyEqual(Yaw, 0.0));
  Pose(Spec, 12 + 2 + 5, FVector::ZeroVector, 0, P, Yaw);
  TestTrue(TEXT("halfway up the second, facing it"), P.Equals(FVector(1000, 500, 0), 1e-6) && FMath::IsNearlyEqual(Yaw, 90.0, 1e-9));
  FVector Q;
  Pose(Spec, 7 + 48 * 3, FVector::ZeroVector, 0, Q, Yaw);
  TestTrue(TEXT("a loop later, the same place"), Q.Equals(FVector(500, 0, 0), 1e-6));
  Spec.Route.Reset();
  TestFalse(TEXT("no route: stands"), Pose(Spec, 1, FVector(5, 5, 5), 30, P, Yaw));
  TestTrue(TEXT("standing, it scans about its yaw"), P.Equals(FVector(5, 5, 5)) && FMath::IsNearlyEqual(Yaw, 30 + Spec.ScanAngle * FMath::Sin(UE_DOUBLE_TWO_PI / Spec.ScanPeriod), 1e-9));
  FString Why;
  Spec.Route = {FVector(0, 0, 0), FVector(0, 0, 0)};
  TestFalse(TEXT("a leg of no length is refused"), CheckSpec(Spec, Why));
  Spec.Route.Reset();
  Spec.HearCap = Spec.AlertAt + 1;
  TestFalse(TEXT("sound alone may not raise the alarm"), CheckSpec(Spec, Why));
  // A placed guard's own values are held to the ranges a compile request is: each judge's loops and divisions take them.
  const auto Breaks = [this](const TCHAR *What, TFunctionRef<void(FSpec &)> Set) {
    FSpec Bad = Defaults();
    FString BadWhy;
    TestTrue(TEXT("the defaults hold"), CheckSpec(Bad, BadWhy));
    Set(Bad);
    TestFalse(What, CheckSpec(Bad, BadWhy));
  };
  Breaks(TEXT("a billion light samples is refused"), [](FSpec &S) { S.LightSamples = 1000000000; });
  Breaks(TEXT("no light sample is refused"), [](FSpec &S) { S.LightSamples = 0; });
  Breaks(TEXT("a stride of 0 is refused"), [](FSpec &S) { S.Stride = 0.0; });
  Breaks(TEXT("a far range past its bound is refused"), [](FSpec &S) { S.Far = 1.0e9; });
  Breaks(TEXT("a surface table of the wrong size is refused"), [](FSpec &S) { S.SurfaceDb.SetNum(3); });
  Breaks(TEXT("a surface louder than 60 dB is refused"), [](FSpec &S) { S.SurfaceDb[1] = 500.0; });
  return true;
}
#endif
