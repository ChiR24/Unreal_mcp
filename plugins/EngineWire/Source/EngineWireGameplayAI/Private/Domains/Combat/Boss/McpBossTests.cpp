// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Combat/Boss/McpBoss.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBossTest, "EngineWire.Combat.BossEncounter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpBoss {
namespace {
// One phase looping Slam then Sweep with no idle, at 10 health.
FSpec Small() {
  FSpec S = Defaults();
  S.MaxHealth = 10;
  S.Phases.SetNum(1);
  S.Phases[0].Loop = {{0, 0}, {1, 0}};
  return S;
}
} // namespace
} // namespace McpBoss

// Known answers: the step's timing, the hurt's guards, the schedule and its conflicts, and the explored fight.
bool FMcpBossTest::RunTest(const FString &Parameters) {
  using namespace McpBoss;
  (void)Parameters;
  FSpec Spec = Small();
  FState S = Start(Spec);
  TArray<int32> Struck;
  for (int32 K = 1; K <= 15 + 2 * Spec.LoopSteps(0); ++K) {
    Hurt(Spec, K <= 15 ? 1.0 : 0.0, S);
    Step(Spec, S);
    if (S.Fired >= 0) {
      Struck.Add(K);
    }
  }
  TestEqual(TEXT("the intro ignores hits"), S.Health, 10.0);
  TestTrue(TEXT("Slam strikes after the 1.5 s intro and its 0.8 s telegraph, Sweep after Slam's 2.3 s and its own 0.6 s"),
           Struck.Num() == 4 && Struck[0] == 23 && Struck[1] == 23 + 15 + 6 && Struck[2] == 23 + Spec.LoopSteps(0));

  const FPhase Again = Spec.Phases[0]; // a copy: an array may not add its own element
  Spec.Phases.Add(Again);
  Spec.Phases[1].Below = 0.5;
  Spec.Phases[1].Transition = 0;
  S = Start(Spec);
  S.Stage = 0;
  S.Health = 5;
  Step(Spec, S);
  TestTrue(TEXT("at half health the second phase begins and, with no transition, telegraphs at once"), S.Phase == 1 && S.bTurned && S.Stage == 0 && S.Warned == 0);
  Hurt(Spec, 9, S);
  TestTrue(TEXT("health stops at none and the boss is beaten"), S.Health == 0.0 && S.bDead);

  FSpec Planned = Defaults();
  const FPlan Made = Plan(Planned, 20);
  TestTrue(TEXT("the default encounter schedules, least idle proved"), Made.Outcome == EPlan::Solved && Made.bOptimal);
  for (int32 P = 0; P < Planned.Phases.Num(); ++P) {
    TestEqual(TEXT("each scheduled loop keeps every rule"), Broken(Planned, P).Num(), 0);
  }
  TestTrue(TEXT("the first loop needs 0.3 s idle after Slam for a 1.5 s punish window"), Made.Idle >= 3);

  const auto Conflict = [&](TFunctionRef<void(FSpec &)> Edit) {
    FSpec X = Defaults();
    Edit(X);
    const FPlan P = Plan(X, 20);
    return P.Outcome == EPlan::Impossible && P.bMinimal ? FString::Join(P.Conflict, TEXT(",")) : FString(TEXT("solved"));
  };
  TestEqual(TEXT("no punishable attack: punish alone"), Conflict([](FSpec &X) {
              for (FAttack &A : X.Attacks) {
                A.bPunish = false;
              }
            }),
            FString(TEXT("punish")));
  TestEqual(TEXT("two attacks round three slots: variety alone"), Conflict([](FSpec &X) { X.Phases[0].Slots = 3; }), FString(TEXT("variety")));
  TestEqual(TEXT("a 5 s gap with no idle: gap and idle"), Conflict([](FSpec &X) {
              X.Phases.SetNum(1);
              X.Rules.MinGap = 50;
              X.Rules.MaxIdle = 0;
              X.Rules.MinPunish = 10; // Slam's recovery alone, so the punish window needs no idle
            }),
            FString(TEXT("gap,idle")));
  TestEqual(TEXT("a telegraph under the bar"), Conflict([](FSpec &X) { X.Attacks[1].Tele = 2; }), FString(TEXT("telegraph")));

  // A phase that names neither attacks nor a loop may use every attack, and its schedule covers them all.
  TSharedPtr<FJsonObject> Payload;
  const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(TEXT(
      "{\"attacks\":[{\"name\":\"A\",\"punish\":true},{\"name\":\"B\"},{\"name\":\"C\"}],\"phases\":[{\"name\":\"One\"},{\"name\":\"Two\",\"below\":0.5}]}"));
  FSpec Read;
  FString Why;
  TestTrue(TEXT("a payload whose phases list no attacks reads"), FJsonSerializer::Deserialize(Reader, Payload) && ReadSpec(Payload, Read, Why));
  for (int32 P = 0; P < Read.Phases.Num(); ++P) {
    TestEqual(TEXT("each phase without a list has every attack"), Read.Phases[P].Attacks.Num(), 3);
  }
  if (Plan(Read, 20).Outcome == EPlan::Solved) {
    for (int32 P = 0; P < Read.Phases.Num(); ++P) {
      TSet<int32> Used;
      for (const FSlot &Step : Read.Phases[P].Loop) {
        Used.Add(Step.Attack);
      }
      TestEqual(TEXT("each phase's loop uses all three attacks"), Used.Num(), 3);
    }
  } else {
    AddError(TEXT("the read encounter schedules"));
  }

  const FExplore E = Explore(Small(), 1.0, 100000);
  TestTrue(TEXT("hitting every step beats 10 health 1 s after the 1.5 s intro"), E.bComplete && E.Kill == 25 && E.Stuck == 0 && E.Reach[0] == 0);
  const FExplore Skip = Explore(Spec, 1.0, 100000);
  TestTrue(TEXT("a phase of 5 hits is left before its loop is seen, at 2 s"), Skip.Skipped == 0 && Skip.SkipSteps == 20 && Skip.Reach[1] == 20);
  return true;
}
#endif
