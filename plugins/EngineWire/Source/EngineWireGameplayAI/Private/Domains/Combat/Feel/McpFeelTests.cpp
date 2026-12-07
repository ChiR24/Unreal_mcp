// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Combat/Feel/McpFeelRules.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFeelTest, "EngineWire.Combat.Feel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The default moveset frame by frame: a jab from idle, its strike, the hit pause and trauma, a buffered light press
// that chains into the cross only once the window opens, a press that runs out, and the arc's edges.
bool FMcpFeelTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpFeel;
  const FSpec Spec = Defaults();
  TArray<int32> None, One = {0};
  bool bTarget = true;
  auto Shape = [&](int32) { return bTarget ? One : None; };
  FState S;
  Step(Spec, 0, Shape, S);
  TestTrue(TEXT("a light press starts the jab at its first frame"), S.Move == 0 && S.Frame == 0 && S.Buffered == INDEX_NONE);
  for (int32 F = 1; F < Spec.Moves[0].Startup; ++F) {
    Step(Spec, INDEX_NONE, Shape, S);
  }
  TestEqual(TEXT("no hit during startup"), S.Hits, 0);
  Step(Spec, INDEX_NONE, Shape, S);
  TestTrue(TEXT("the first active frame hits and pauses"), S.Hits == 1 && S.Freeze == Spec.Moves[0].Hitstop && S.Frozen.Num() == 1);
  TestTrue(TEXT("trauma added, then decayed a frame"), FMath::IsNearlyEqual(S.Trauma, 0.25 - 1.0 / 60.0, 1e-9));
  Step(Spec, 0, Shape, S);
  TestTrue(TEXT("a press in the pause is buffered, nothing moves"), S.Buffered == 0 && S.Frame == Spec.Moves[0].Startup && S.Freeze == Spec.Moves[0].Hitstop - 1);
  for (int32 F = 1; F < Spec.Moves[0].Hitstop; ++F) {
    Step(Spec, INDEX_NONE, Shape, S);
  }
  TestTrue(TEXT("the pause ends and lets go of the target"), S.Freeze == 0 && S.Frozen.Num() == 0);
  Step(Spec, INDEX_NONE, Shape, S);
  TestEqual(TEXT("one hit a swing"), S.Hits, 1);
  TestEqual(TEXT("the buffered press waits for the window"), S.Move, 0);
  bTarget = false;
  int32 Frames = 0;
  while (S.Move == 0 && Frames++ < 60) {
    Step(Spec, INDEX_NONE, Shape, S);
  }
  TestTrue(TEXT("the buffered press chains into the cross once the window opens"), S.Move == 1 && S.Frame == 0 && S.HitThisSwing.Num() == 0);

  // A light press early in the heavy (which chains into nothing) runs out long before the heavy ends.
  FState Late;
  Step(Spec, 1, Shape, Late);
  Step(Spec, 0, Shape, Late);
  for (int32 F = 0; F < Spec.Buffer + 1; ++F) {
    Step(Spec, INDEX_NONE, Shape, Late);
  }
  TestEqual(TEXT("a press too early runs out of the buffer"), Late.Buffered, INDEX_NONE);
  while (Late.Move >= 0) {
    Step(Spec, INDEX_NONE, Shape, Late);
  }
  Step(Spec, INDEX_NONE, Shape, Late);
  TestEqual(TEXT("so the heavy ends in idle, not a jab"), Late.Move, INDEX_NONE);

  const FMove &Jab = Spec.Moves[0];
  const double Edge = FMath::DegreesToRadians(Jab.Arc / 2.0);
  TestTrue(TEXT("ahead at half range is in"), InArc(Jab, FVector::ForwardVector, {Jab.Range * 0.5, 0, 0}));
  TestTrue(TEXT("just inside the edge is in"), InArc(Jab, FVector::ForwardVector, FVector(FMath::Cos(Edge - 0.01), FMath::Sin(Edge - 0.01), 0) * (Jab.Range - 1)));
  TestFalse(TEXT("just outside the edge is out"), InArc(Jab, FVector::ForwardVector, FVector(FMath::Cos(Edge + 0.01), FMath::Sin(Edge + 0.01), 0) * 50));
  TestFalse(TEXT("past the range is out"), InArc(Jab, FVector::ForwardVector, {Jab.Range + 1, 0, 0}));
  TestFalse(TEXT("behind is out"), InArc(Jab, FVector::ForwardVector, {-50, 0, 0}));
  // A body 100 wide and 230 tall (a 2.6x hero): struck at its side and its middle, not only within reach of its centre.
  const FVector Big(100, 100, 230);
  TestTrue(TEXT("a big body whose centre is past the range is in"), InArc(Jab, FVector::ForwardVector, {Jab.Range + 90, 0, 0}, Big));
  TestFalse(TEXT("but not past range and body"), InArc(Jab, FVector::ForwardVector, {Jab.Range + 110, 0, 0}, Big));
  TestTrue(TEXT("a tall body whose centre is above the height is in"), InArc(Jab, FVector::ForwardVector, {50, 0, Jab.Height + 200}, Big));
  TestFalse(TEXT("which a point there is not"), InArc(Jab, FVector::ForwardVector, {50, 0, Jab.Height + 200}));

  const TArray<FPath> Ways = Paths(Spec);
  TestTrue(TEXT("the hook is two chains from idle"), Ways[2].bReachable && Ways[2].Start == 0 && Ways[2].Hops.Num() == 2);
  FMcpRuleJudge Judge;
  JudgeData(Spec, Ways, Judge);
  TestEqual(TEXT("the defaults keep every data rule"), Judge.Failed(), 0);
  FSpec Bad = Spec;
  Bad.Moves[3].Hitstop = 2;
  FMcpRuleJudge Strict;
  JudgeData(Bad, Paths(Bad), Strict);
  TestTrue(TEXT("a heavy blow pausing less than a jab is caught"), Strict.Failed() > 0);
  return true;
}
#endif
