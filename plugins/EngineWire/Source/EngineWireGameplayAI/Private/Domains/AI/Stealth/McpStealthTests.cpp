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
    Step(Spec, 1.0, S);
    ++Steps;
  }
  TestEqual(TEXT("alerted after AlertAt / Gain"), Steps, static_cast<int32>(FMath::CeilToInt(Spec.AlertAt / Spec.Gain / StepSeconds - 1e-9)));
  for (int32 K = 0; K < Spec.ForgetSteps(); ++K) {
    Step(Spec, 0.0, S);
  }
  TestEqual(TEXT("held while remembered"), S.Alertness, Spec.AlertAt);
  int32 Searching = 0;
  while (S.State != EState::Unaware && Searching < 10000) {
    Step(Spec, 0.0, S);
    Searching += S.State == EState::Searching ? 1 : 0;
  }
  TestTrue(TEXT("searched before forgetting"), Searching > 0);
  TestEqual(TEXT("forgotten"), S.Alertness, 0.0);
  FState Glimpse;
  Step(Spec, 0.6, Glimpse);
  TestEqual(TEXT("a glimpse is not yet suspicion"), Glimpse.State, EState::Unaware);
  for (int32 K = 0; K < 8; ++K) {
    Step(Spec, 0.6, Glimpse);
  }
  TestEqual(TEXT("a look is"), Glimpse.State, EState::Suspicious);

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
  return true;
}
#endif
