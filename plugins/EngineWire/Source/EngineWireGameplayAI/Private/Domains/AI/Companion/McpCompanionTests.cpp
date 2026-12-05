// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Companion/McpCompanion.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCompanionTest, "EngineWire.AI.Companion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The model's known answers: the slot in the leader's frame, settling with its hysteresis, idling into a wander and
// its repick, stepping out of a walking leader's way, the unseen teleport, the camera's cone, and the request's checks.
bool FMcpCompanionTest::RunTest(const FString &) {
  using namespace McpCompanion;
  FSpec Spec;
  const FVector L(1000, 0, 100);
  TestTrue(TEXT("the slot behind and right of a leader facing +X"), Slot(Spec, L, 0).Equals(L + FVector(-200, 150, 0), 1e-9));
  TestTrue(TEXT("facing +Y it turns with the leader"), Slot(Spec, L, 90).Equals(L + FVector(-150, -200, 0), 1e-9));

  FInput In;
  In.LeaderAt = L;
  In.Here = Slot(Spec, L, 0);
  In.Wander = L + FVector(0, 300, 0);
  FState S;
  Decide(Spec, In, S);
  TestTrue(TEXT("at its slot it is settled"), S.Mode == static_cast<int32>(EMode::Settled) && !S.bChanged && FMath::IsNearlyEqual(S.Still, StepSeconds));
  In.Here = Slot(Spec, L, 0) + FVector(Spec.Arrive * 1.5, 0, 0);
  Decide(Spec, In, S);
  TestTrue(TEXT("settled, it holds until twice the arrive distance"), S.Mode == static_cast<int32>(EMode::Settled));
  S.Mode = static_cast<int32>(EMode::Walk);
  S.Still = 0;
  In.LeaderSpeed = 200;
  In.LeaderAt = L + FVector(0, 0, 0);
  In.Here = Slot(Spec, L, 0) - FVector(0, Spec.Arrive * 1.5, 0);
  Decide(Spec, In, S);
  TestTrue(TEXT("walking, it walks on until the arrive distance"), S.Mode == static_cast<int32>(EMode::Walk) && S.Speed == Spec.Walk && S.Still == 0.0);
  In.Here = Slot(Spec, L, 0) - FVector(Spec.RunAt + 1, 0, 0);
  Decide(Spec, In, S);
  TestTrue(TEXT("far behind it runs"), S.Mode == static_cast<int32>(EMode::Run) && S.Speed == Spec.Run && S.bChanged);

  // Standing at its slot beside a still leader: settled, then wandering after IdleAfter, repicking every WanderSeconds.
  In.LeaderSpeed = 0;
  In.Here = Slot(Spec, L, 0);
  S = FState();
  int32 Steps = 0;
  while (S.Mode != static_cast<int32>(EMode::Wander) && Steps < 1000) {
    Decide(Spec, In, S);
    ++Steps;
  }
  TestEqual(TEXT("it wanders after the idle time"), Steps, FMath::RoundToInt32(Spec.IdleAfter / StepSeconds));
  TestTrue(TEXT("to the wander point, walking"), S.Goal.Equals(In.Wander) && S.Speed == Spec.Walk && FMath::IsNearlyEqual(S.WanderClock, Spec.WanderSeconds));
  In.Wander = L - FVector(0, 300, 0);
  int32 Repick = 0;
  while (!S.Goal.Equals(In.Wander) && Repick < 1000) {
    Decide(Spec, In, S);
    ++Repick;
  }
  TestEqual(TEXT("it picks a new point when the wander time runs out"), Repick, FMath::RoundToInt32(Spec.WanderSeconds / StepSeconds));
  In.Here = Slot(Spec, L, 0) - FVector(Spec.RunAt + 1, 0, 0);
  Decide(Spec, In, S);
  TestTrue(TEXT("far behind a still leader it runs back instead of wandering"), S.Mode == static_cast<int32>(EMode::Run) && S.bChanged);

  // In front of a walking leader and inside its clearance: it steps aside, to its own side.
  In.LeaderSpeed = 300;
  In.Here = L + FVector(150, 30, 0);
  Decide(Spec, In, S);
  TestTrue(TEXT("in the way it yields"), S.Mode == static_cast<int32>(EMode::Yield) && S.Goal.Equals(In.Here + FVector(0, Spec.Clearance * 2, 0), 1e-9) && S.Speed == Spec.Run);
  In.Here = L + FVector(150, -30, 0);
  Decide(Spec, In, S);
  TestTrue(TEXT("to the left when left of the line"), S.Goal.Equals(In.Here - FVector(0, Spec.Clearance * 2, 0), 1e-9));

  // Past the leash: teleported to the slot when neither it nor the slot is seen, else it runs.
  In.Here = L + FVector(-Spec.Leash - 10, 0, 0);
  In.bSeenSlot = true;
  Decide(Spec, In, S);
  TestTrue(TEXT("seen, it runs instead"), S.Mode == static_cast<int32>(EMode::Run) && !S.bTeleported);
  In.bSeenSlot = false;
  Decide(Spec, In, S);
  TestTrue(TEXT("unseen, it teleports to the slot"), S.Mode == static_cast<int32>(EMode::Teleport) && S.bTeleported && S.Goal.Equals(Slot(Spec, L, 0), 1e-9));

  // The camera: within half the view angle and the reach.
  const FVector Eye(0, 0, 0), Ahead(1, 0, 0);
  TestTrue(TEXT("30 degrees off sees"), InCone(Spec, FRotator(0, 30, 0).Vector() * 500, Eye, Ahead));
  TestFalse(TEXT("60 degrees off does not"), InCone(Spec, FRotator(0, 60, 0).Vector() * 500, Eye, Ahead));
  TestFalse(TEXT("past its reach does not"), InCone(Spec, Ahead * (Spec.SightRange + 1), Eye, Ahead));

  FSpec Read;
  FString Why;
  const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
  Payload->SetNumberField(TEXT("arriveDistance"), 700);
  TestFalse(TEXT("an arrive distance past the run distance is refused"), ReadSpec(Payload, Read, Why));
  Payload->SetNumberField(TEXT("arriveDistance"), 50);
  Payload->SetNumberField(TEXT("walkSpeed"), 800);
  TestFalse(TEXT("walking faster than running is refused"), ReadSpec(Payload, Read, Why));
  Payload->SetNumberField(TEXT("walkSpeed"), 250);
  Payload->SetBoolField(TEXT("mount"), true);
  TestTrue(TEXT("a mount reads"), ReadSpec(Payload, Read, Why) && Read.bMount && Read.Arrive == 50 && Read.Walk == 250);
  return true;
}
#endif
