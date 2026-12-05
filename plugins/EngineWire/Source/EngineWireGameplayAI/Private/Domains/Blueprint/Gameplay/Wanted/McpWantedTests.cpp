// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Blueprint/Gameplay/Wanted/McpWanted.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWantedTest, "EngineWire.Blueprint.WantedSystem",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The helpers live in McpWanted, not behind a using-directive: one would leak into every file a unity build joins.
namespace McpWanted {
namespace {

// The Wanted recipe's logic in C++, with switches that break it the ways a hand-built one breaks.
class FReference final : public IMachine {
public:
  FConfig Config;
  FState S;
  bool bIgnoreWitness = false, bNoHysteresis = false, bCoolInSight = false;

  FState Get() const override { return S; }
  void Set(const FState &State) override { S = State; }
  void Update() {
    int32 Target = 0, Keep = 0;
    for (const double Threshold : Config.Thresholds) {
      Target += S.Heat >= Threshold ? 1 : 0;
      Keep += S.Heat >= Threshold - (bNoHysteresis ? 0.0 : Config.Margin) ? 1 : 0;
    }
    S.Level = FMath::Max(Target, FMath::Min(S.Level, Keep));
  }
  void Crime(FName Name, bool bWitnessed) override {
    const FCrime *Found = Config.Crimes.FindByPredicate([&](const FCrime &C) { return C.Name == Name; });
    if ((bWitnessed || bIgnoreWitness) && Found) {
      S.Heat = FMath::Min(S.Heat + Found->Heat, Config.MaxHeat);
      S.Unseen = 0.0;
      Update();
    }
  }
  void Seen(bool bSeen) override {
    S.bSeen = bSeen;
    S.Unseen = bSeen ? 0.0 : S.Unseen;
  }
  void Advance(double Seconds) override {
    if (S.bSeen && !bCoolInSight) {
      return;
    }
    S.Unseen += Seconds;
    if (S.Unseen >= Config.Cooldown) {
      S.Heat = FMath::Max(S.Heat - Config.Decay * Seconds, 0.0);
      Update();
    }
  }
  bool Units(int32 Level, int32 &Out) override {
    if (!Config.Responses.IsValidIndex(Level)) {
      return false;
    }
    Out = Config.Responses[Level];
    return true;
  }
};

FConfig Default() {
  FConfig Config;
  Config.Thresholds = {10.0, 30.0, 50.0, 70.0, 90.0};
  Config.Crimes = {{TEXT("Trespass"), 10.0}, {TEXT("Theft"), 20.0}, {TEXT("Assault"), 35.0}, {TEXT("Murder"), 60.0}};
  Config.Responses = {0, 2, 4, 8, 12, 16};
  return Config;
}

int32 FailedOf(const FCheck &Check, const TCHAR *Rule) {
  for (const TPair<FString, FRule> &Each : Check.Rules) {
    if (Each.Key == Rule) {
      return Each.Value.Failed;
    }
  }
  return -1;
}
} // namespace
} // namespace McpWanted

// The recipe's logic passes every rule over the whole space; each way of breaking it fails its own rule with a trace
// from rest; refused settings are refused; a search cut short says so.
bool FMcpWantedTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpWanted;
  FReference Good;
  Good.Config = Default();
  TestEqual(TEXT("the defaults are accepted"), Refusal(Good.Config), FString());
  const FCheck Pass = Check(Good, Good.Config, FCheckSpec());
  TestEqual(TEXT("the recipe's logic breaks nothing"), Pass.Failed(), 0);
  TestTrue(TEXT("the whole space explored"), Pass.bComplete && Pass.States > 100);
  TestEqual(TEXT("every level reached"), Pass.Reached.Num(), 6);

  FReference Deaf = Good;
  Deaf.bIgnoreWitness = true;
  const FCheck Heard = Check(Deaf, Deaf.Config, FCheckSpec());
  TestTrue(TEXT("a crime no one saw is caught"), FailedOf(Heard, TEXT("unwitnessed")) > 0);
  const FViolation *First = Heard.Violations.FindByPredicate([](const FViolation &V) { return V.Rule == TEXT("unwitnessed"); });
  TestTrue(TEXT("with the action that broke it"), First && First->Trace.Num() > 0 && First->Trace.Last().StartsWith(TEXT("unwitnessed")));

  FReference Flicker = Good;
  Flicker.bNoHysteresis = true;
  TestTrue(TEXT("a level that falls at its threshold breaks the band"), FailedOf(Check(Flicker, Flicker.Config, FCheckSpec()), TEXT("band")) > 0);

  FReference Leaky = Good;
  Leaky.bCoolInSight = true;
  TestTrue(TEXT("heat cooling in sight is caught"), FailedOf(Check(Leaky, Leaky.Config, FCheckSpec()), TEXT("seen_holds")) > 0);

  FReference Weak = Good;
  Weak.Config.Crimes = {{TEXT("Jaywalk"), 1.0}};
  Weak.Config.MaxHeat = 5.0;
  Weak.Config.Thresholds = {6.0};
  Weak.Config.Margin = 1.0;
  Weak.Config.Responses = {0, 1};
  TestTrue(TEXT("a threshold above the most heat is refused"), !Refusal(Weak.Config).IsEmpty());
  TestTrue(TEXT("and a level no state reaches is caught"), FailedOf(Check(Weak, Weak.Config, FCheckSpec()), TEXT("reachable")) == 1);

  FReference Fewer = Good;
  Fewer.Config.Responses = {0, 2, 4, 3, 12, 16};
  TestEqual(TEXT("fewer responders at a higher level"), FailedOf(Check(Fewer, Fewer.Config, FCheckSpec()), TEXT("response")), 1);

  FConfig Stuck = Default();
  Stuck.Margin = 10.0;
  TestTrue(TEXT("a first threshold within the margin is refused (level 1 would never fall)"), !Refusal(Stuck).IsEmpty());
  FReference Held = Good;
  Held.Config = Stuck;
  TestTrue(TEXT("and the checker finds no escape"), FailedOf(Check(Held, Held.Config, FCheckSpec()), TEXT("escape")) > 0);

  FCheckSpec Small;
  Small.MaxStates = 100;
  const FCheck Cut = Check(Good, Good.Config, Small);
  TestTrue(TEXT("a search cut short says so"), !Cut.bComplete && Cut.States == 100);
  return true;
}
#endif
