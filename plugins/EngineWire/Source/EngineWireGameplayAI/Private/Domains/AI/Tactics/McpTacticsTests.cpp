// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Tactics/McpTactics.h"
#include "Domains/AI/Tactics/McpTacticsPlan.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTacticsTest, "EngineWire.AI.SquadTactics", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpTactics {
namespace {

FRaw Item(float Move, bool bCovered, TArray<float> Claims = {}) {
  FRaw R;
  R.Move = Move;
  R.Threat = 1000;
  R.bCovered = bCovered;
  R.Claims = MoveTemp(Claims);
  return R;
}

// Every assignment, by hand: the most soldiers covered, then the least total.
void Brute(const FSquad &Squad, int32 M, TArray<int32> &Pick, int32 &BestCovered, double &BestTotal) {
  if (M == Squad.Cost.Num()) {
    int32 Covered = 0;
    double Total = 0;
    for (int32 I = 0; I < Pick.Num(); ++I) {
      for (int32 J = 0; J < I; ++J) {
        if (Pick[I] != INDEX_NONE && Pick[J] != INDEX_NONE && (Pick[I] == Pick[J] || FVector::Dist(Squad.Points[Pick[I]], Squad.Points[Pick[J]]) < Squad.Spacing)) {
          return;
        }
      }
      Covered += Pick[I] != INDEX_NONE ? 1 : 0;
      Total += Pick[I] != INDEX_NONE ? Squad.Cost[I][Pick[I]] : 0;
    }
    if (Covered > BestCovered || (Covered == BestCovered && Total < BestTotal)) {
      BestCovered = Covered;
      BestTotal = Total;
    }
    return;
  }
  for (int32 P = INDEX_NONE; P < Squad.Points.Num(); ++P) {
    if (P == INDEX_NONE || Squad.Cost[M][P] >= 0) {
      Pick[M] = P;
      Brute(Squad, M + 1, Pick, BestCovered, BestTotal);
    }
  }
}
} // namespace
} // namespace McpTactics

// The query model's known answers (the engine's normalization, filters before scores, and a single-result run
// scoring before its cover filter), and the squad's assignment against every assignment tried by hand.
bool FMcpTacticsTest::RunTest(const FString &Parameters) {
  using namespace McpTactics;
  (void)Parameters;
  FSpec Spec;
  Spec.FlankWeight = 0;
  Spec.PeekWeight = 0;
  TArray<FRaw> Items = {Item(100, true), Item(200, true), Item(400, true)};
  TArray<FScored> All = Evaluate(Spec, Items, EMode::All);
  TestTrue(TEXT("all three pass, nearest first"), All.Num() == 3 && All[0].Index == 0 && All[2].Index == 2);
  TestTrue(TEXT("scores 1 - d/400, then normalized by the best: 1, 2/3, 0"),
           All.Num() == 3 && FMath::IsNearlyEqual(All[0].Score, 1.f) && FMath::IsNearlyEqual(All[1].Score, 2.f / 3.f, 1e-6f) && All[2].Score == 0.f);

  Items[0].bCovered = false;
  const TArray<FScored> One = Evaluate(Spec, Items, EMode::Single);
  TestTrue(TEXT("a single result scores the uncovered point too, then picks the best covered one: 1 - 200/400"),
           One.Num() == 1 && One[0].Index == 1 && FMath::IsNearlyEqual(One[0].Score, 0.5f));
  All = Evaluate(Spec, Items, EMode::All);
  TestTrue(TEXT("all matching filters cover first"), All.Num() == 2 && All[0].Index == 1 && All[0].Score == 1.f && All[1].Score == 0.f);

  Items = {Item(100, true, {float(Spec.Spacing - 1)}), Item(300, true, {float(Spec.Spacing + 1)})};
  const TArray<FScored> Clear = Evaluate(Spec, Items, EMode::Single);
  TestTrue(TEXT("a point inside a squadmate's spacing is filtered"), Clear.Num() == 1 && Clear[0].Index == 1);
  Items[0].Move = Spec.MaxMove + 1;
  TestFalse(TEXT("a point out of reach fails"), Passes(Spec, Items[0], false));

  FSquad Line;
  Line.Spacing = 250;
  Line.Points = {FVector(0, 0, 0), FVector(100, 0, 0), FVector(400, 0, 0)};
  Line.Cost = {{10, 20, 300}, {15, 5, 100}};
  const FAssignment Two = Assign(Line, 100000);
  TestTrue(TEXT("two soldiers cannot share the near pair: 10 + 100"), Two.Covered == 2 && FMath::IsNearlyEqual(Two.Total, 110.0) && Two.bProved);

  FRandomStream Random(52);
  int32 Agreed = 0;
  for (int32 Case = 0; Case < 60; ++Case) {
    FSquad S;
    S.Spacing = 250;
    const int32 M = Random.RandRange(1, 4), P = Random.RandRange(1, 7);
    for (int32 I = 0; I < P; ++I) {
      S.Points.Add(FVector(Random.FRandRange(0, 900), Random.FRandRange(0, 900), 0));
    }
    for (int32 I = 0; I < M; ++I) {
      TArray<double> &Row = S.Cost.Add_GetRef(TArray<double>());
      for (int32 J = 0; J < P; ++J) {
        Row.Add(Random.FRand() < 0.25f ? -1.0 : Random.FRandRange(10, 1000));
      }
    }
    TArray<int32> Pick;
    Pick.Init(INDEX_NONE, M);
    int32 BestCovered = -1;
    double BestTotal = 0;
    Brute(S, 0, Pick, BestCovered, BestTotal);
    const FAssignment Got = Assign(S, 1000000);
    Agreed += Got.bProved && Got.Covered == BestCovered && FMath::IsNearlyEqual(Got.Total, BestTotal, 1e-6) ? 1 : 0;
  }
  TestEqual(TEXT("the search finds the best of every assignment in 60 random squads"), Agreed, 60);

  // Suppressive fire: 0.6 s on, 0.9 s off, from the frame the order turns to suppress.
  FSpec Fire;
  FFire F;
  const auto At = [&](bool bSuppress, double Now) {
    FireStep(Fire, bSuppress, Now, F);
    return F.bFiring;
  };
  TestFalse(TEXT("no fire without the order"), At(false, 5.0));
  TestTrue(TEXT("the burst starts with the order"), At(true, 10.0) && F.Since == 10.0);
  TestTrue(TEXT("and runs its 0.6 s"), At(true, 10.59));
  TestFalse(TEXT("then pauses"), At(true, 10.61) || At(true, 11.49));
  TestTrue(TEXT("the next burst comes 1.5 s after the first"), At(true, 11.51) && F.Since == 10.0);
  TestFalse(TEXT("a new order stops it"), At(false, 11.6));
  TestTrue(TEXT("suppressing again starts a burst at once"), At(true, 12.2) && F.Since == 12.2);
  // The pose: crouched at rest under an order, standing to fire, to move, or with no order.
  TestTrue(TEXT("in cover at rest: crouched"), CrouchStep(Fire, int32(EOrder::Cover), 5.0, false));
  TestFalse(TEXT("firing: up over the cover"), CrouchStep(Fire, int32(EOrder::Suppress), 0.0, true));
  TestTrue(TEXT("in the pause: back down"), CrouchStep(Fire, int32(EOrder::Suppress), 0.0, false));
  TestFalse(TEXT("on the move: standing"), CrouchStep(Fire, int32(EOrder::Advance), 300.0, false));
  TestFalse(TEXT("no order: standing"), CrouchStep(Fire, int32(EOrder::Hold), 0.0, false));
  FSpec Upright = Fire;
  Upright.bCrouchInCover = false;
  TestFalse(TEXT("crouching off: standing"), CrouchStep(Upright, int32(EOrder::Cover), 0.0, false));
  return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTacticsProofCountsTest, "EngineWire.AI.SquadTactics.ProofCounts",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: unsent, planStates is 200 and fireFrames 600; whole numbers in range read as sent; a fraction, a number
// past the range or past 32 bits is refused, never cast.
bool FMcpTacticsProofCountsTest::RunTest(const FString &Parameters) {
  const auto Read = [](double PlanStates, double FireFrames, int32 &OutPlan, int32 &OutFire) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    if (PlanStates >= -1.0e300) Payload->SetNumberField(TEXT("planStates"), PlanStates);
    if (FireFrames >= -1.0e300) Payload->SetNumberField(TEXT("fireFrames"), FireFrames);
    FString Why;
    return McpTactics::ReadProofCounts(Payload, OutPlan, OutFire, Why);
  };
  int32 Plan = -1, Fire = -1;
  TestTrue(TEXT("unsent reads the defaults"), Read(-2.0e300, -2.0e300, Plan, Fire) && Plan == 200 && Fire == 600);
  TestTrue(TEXT("whole numbers in range read as sent"), Read(2000.0, 0.0, Plan, Fire) && Plan == 2000 && Fire == 0);
  TestFalse(TEXT("a fraction is refused"), Read(2.5, 600.0, Plan, Fire));
  TestFalse(TEXT("past the range is refused"), Read(200.0, 20001.0, Plan, Fire));
  TestFalse(TEXT("past 32 bits is refused"), Read(1.0e12, 600.0, Plan, Fire));
  TestFalse(TEXT("below 0 is refused"), Read(-1.0, 600.0, Plan, Fire));
  return true;
}
#endif
