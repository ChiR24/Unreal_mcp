// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Tactics/McpTacticsPlan.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTacticsPlanTest, "EngineWire.AI.SquadTactics.Planner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpTactics {
namespace {
struct FSoldier {
  bool bHidden, bPeek, bMoving;
  double Dist;
  EOrder Now;
};
FSquadState Squad(std::initializer_list<FSoldier> Soldiers) {
  FSquadState S;
  for (const FSoldier &Each : Soldiers) {
    S.Hidden.Add(Each.bHidden);
    S.Peek.Add(Each.bPeek);
    S.Moving.Add(Each.bMoving);
    S.Dist.Add(Each.Dist);
    S.Now.Add(int32(Each.Now));
  }
  return S;
}
TArray<int32> Of(std::initializer_list<EOrder> Orders) {
  TArray<int32> Out;
  for (const EOrder O : Orders) {
    Out.Add(int32(O));
  }
  return Out;
}
} // namespace
} // namespace McpTactics

// The fire-and-maneuver domain's known answers, and its properties over many drawn squads: every free soldier seen is
// sent to cover, a soldier is sent to advance only with enough squadmates suppressing, never more at once than
// maxBounders, and as many advance as the best of every binding of watchers and bounders allows.
bool FMcpTacticsPlanTest::RunTest(const FString &Parameters) {
  using namespace McpTactics;
  (void)Parameters;
  FSpec Spec; // overwatch 1, maxBounders 1, engage 1500
  using E = EOrder;
  // Recover: the seen soldier hides; the one that can fire suppresses, the other holds.
  FPlan P = Plan(Spec, Squad({{false, false, false, 2000, E::Hold}, {true, true, false, 1000, E::Hold}, {true, false, false, 1000, E::Hold}}));
  TestTrue(TEXT("recover"), P.Orders == Of({E::Cover, E::Suppress, E::Hold}));
  // Advance: the nearest that can fire watches, the farthest beyond engage bounds.
  P = Plan(Spec, Squad({{true, true, false, 1200, E::Hold}, {true, true, false, 2500, E::Hold}, {true, false, false, 3000, E::Hold}}));
  TestTrue(TEXT("advance"), P.Orders == Of({E::Suppress, E::Suppress, E::Advance}));
  // No one can fire: the advance is not taken (one backtrack), all hold.
  P = Plan(Spec, Squad({{true, false, false, 1200, E::Hold}, {true, false, false, 2500, E::Hold}}));
  TestTrue(TEXT("no overwatch"), P.Orders == Of({E::Hold, E::Hold}));
  TestEqual(TEXT("no overwatch backtracks"), P.Backtracks, 1);
  // Overwatch lost while one advances: it is recalled to cover.
  P = Plan(Spec, Squad({{true, false, false, 1200, E::Suppress}, {false, false, true, 2500, E::Advance}}));
  TestTrue(TEXT("recall"), P.Orders == Of({E::Hold, E::Cover}));
  // Overwatch kept while one advances: the bound goes on, no second one.
  P = Plan(Spec, Squad({{true, true, false, 1200, E::Hold}, {false, false, true, 2500, E::Advance}, {true, false, false, 3000, E::Hold}}));
  TestTrue(TEXT("guard"), P.Orders == Of({E::Suppress, E::Advance, E::Hold}));
  // Seen while one advances: the seen one hides, and the advance is still guarded, or else recalled.
  P = Plan(Spec, Squad({{false, false, false, 1000, E::Hold}, {true, true, false, 1200, E::Hold}, {false, false, true, 2500, E::Advance}}));
  TestTrue(TEXT("recover, guarded"), P.Orders == Of({E::Cover, E::Suppress, E::Advance}));
  P = Plan(Spec, Squad({{false, false, false, 1000, E::Hold}, {true, false, false, 1200, E::Hold}, {false, false, true, 2500, E::Advance}}));
  TestTrue(TEXT("recover, recalled"), P.Orders == Of({E::Cover, E::Hold, E::Cover}));
  // Two to watch: the only far soldier that could fire is needed to watch, so nobody bounds.
  FSpec Two = Spec;
  Two.Overwatch = 2;
  P = Plan(Two, Squad({{true, true, false, 1200, E::Hold}, {true, true, false, 2500, E::Hold}}));
  TestTrue(TEXT("both watch, none left to bound"), P.Orders == Of({E::Suppress, E::Suppress}));

  FRandomStream Rng(11);
  for (int32 J = 0; J < 4000; ++J) {
    FSpec S = Spec;
    S.Overwatch = Rng.RandHelper(3);
    S.MaxBounders = 1 + Rng.RandHelper(3);
    FSquadState Q;
    for (int32 I = 0, N = 1 + Rng.RandHelper(8); I < N; ++I) {
      const bool bMoving = Rng.FRand() < 0.25f;
      Q.Hidden.Add(Rng.FRand() < 0.7f);
      Q.Peek.Add(Rng.FRand() < 0.5f);
      Q.Moving.Add(bMoving);
      Q.Dist.Add(Rng.FRandRange(300.f, 3500.f));
      Q.Now.Add(bMoving ? 1 + Rng.RandHelper(2) : Rng.RandHelper(4));
    }
    P = Plan(S, Q);
    int32 Sent = 0, Watching = 0, Advancing = 0;
    for (int32 I = 0; I < Q.Num(); ++I) {
      if (!Q.Moving[I] && !Q.Hidden[I] && P.Orders[I] != int32(E::Cover)) {
        AddError(FString::Printf(TEXT("squad %d: soldier %d is seen and free but not sent to cover"), J, I));
      }
      if (Q.Moving[I] && P.Orders[I] != Q.Now[I] && !(Q.Now[I] == int32(E::Advance) && P.Orders[I] == int32(E::Cover))) {
        AddError(FString::Printf(TEXT("squad %d: soldier %d on its way had its order changed other than by a recall"), J, I));
      }
      Sent += !Q.Moving[I] && P.Orders[I] == int32(E::Advance) ? 1 : 0;
      Advancing += Q.Moving[I] && Q.Now[I] == int32(E::Advance) && P.Orders[I] == int32(E::Advance) ? 1 : 0;
      Watching += !Q.Moving[I] && P.Orders[I] == int32(E::Suppress) && Q.Hidden[I] && Q.Peek[I] ? 1 : 0;
    }
    // Bindings: the planner binds watchers nearest-first and bounders farthest-first, backtracking over methods only.
    // Against every binding (each set of Overwatch watchers among the free soldiers that can fire, the rest beyond
    // engage free to bound) it sends as many to advance as any binding could, so no binding backtracking is lost.
    bool bSeen = false;
    int32 Already = 0;
    TArray<int32> Free;
    for (int32 I = 0; I < Q.Num(); ++I) {
      bSeen = bSeen || (!Q.Moving[I] && !Q.Hidden[I]);
      Already += Q.Moving[I] && Q.Now[I] == int32(E::Advance) ? 1 : 0;
      if (!Q.Moving[I]) {
        Free.Add(I);
      }
    }
    int32 Best = 0;
    for (int32 Mask = 0; !bSeen && Mask < (1 << Free.Num()); ++Mask) {
      int32 Watchers = 0, Bounders = 0;
      bool bValid = true;
      for (int32 F = 0; F < Free.Num(); ++F) {
        const int32 I = Free[F];
        if (Mask & (1 << F)) {
          bValid = bValid && Q.Hidden[I] && Q.Peek[I];
          ++Watchers;
        } else {
          Bounders += Q.Dist[I] > S.Engage ? 1 : 0;
        }
      }
      if (bValid && Watchers == S.Overwatch) {
        Best = FMath::Max(Best, FMath::Min(Bounders, S.MaxBounders - Already));
      }
    }
    if (!bSeen && Sent != Best) {
      AddError(FString::Printf(TEXT("squad %d: %d sent to advance where the best binding sends %d"), J, Sent, Best));
    }
    if (Sent > 0 && (Watching < S.Overwatch || Sent + Advancing > S.MaxBounders)) {
      AddError(FString::Printf(TEXT("squad %d: %d sent to advance (%d already) with %d suppressing"), J, Sent, Advancing, Watching));
    }
    if (Advancing > 0 && Watching < S.Overwatch) {
      AddError(FString::Printf(TEXT("squad %d: soldiers advance with %d suppressing and were not recalled"), J, Watching));
    }
  }
  return true;
}
#endif
