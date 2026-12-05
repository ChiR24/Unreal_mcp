// Copyright (c) 2025 EngineWire Contributors
// The wanted-system model checker: a breadth-first search over the states the machine reaches from rest, judging each
// state and each transition, then every state's way out (escape) and the responses. Pure: the machine is an interface.
#include "Domains/Blueprint/Gameplay/Wanted/McpWanted.h"

namespace McpWanted {
namespace {
constexpr double Eps = 1e-4;
constexpr int32 MaxViolations = 50;

struct FStateKey {
  int64 Heat;
  int32 Level;
  int64 Unseen;
  bool bSeen;
  bool operator==(const FStateKey &Other) const {
    return Heat == Other.Heat && Level == Other.Level && Unseen == Other.Unseen && bSeen == Other.bSeen;
  }
  friend uint32 GetTypeHash(const FStateKey &Key) {
    return HashCombine(HashCombine(::GetTypeHash(Key.Heat), ::GetTypeHash(Key.Level)),
                       HashCombine(::GetTypeHash(Key.Unseen), ::GetTypeHash(Key.bSeen)));
  }
};

// Time out of sight past the cooldown behaves the same however long it has been, so it is kept at the cooldown and the
// states stay finite.
FState Canon(FState State, const FConfig &Config) {
  State.Unseen = FMath::Min(State.Unseen, Config.Cooldown);
  return State;
}

FStateKey KeyOf(const FState &State) {
  return {FMath::RoundToInt64(State.Heat / Eps), State.Level, FMath::RoundToInt64(State.Unseen / Eps), State.bSeen};
}

int32 Reached(const FConfig &Config, double Heat, double Below) {
  int32 Count = 0;
  for (const double Threshold : Config.Thresholds) {
    Count += Heat >= Threshold - Below ? 1 : 0;
  }
  return Count;
}

FString Describe(const FState &State) {
  return FString::Printf(TEXT("heat %.2f, level %d, %s%s"), State.Heat, State.Level,
                         State.bSeen ? TEXT("seen") : TEXT("unseen"),
                         State.bSeen ? TEXT("") : *FString::Printf(TEXT(" %.1f s"), State.Unseen));
}

struct FSearch {
  FCheck &Out;
  TArray<FState> States;
  TArray<int32> Parent;
  TArray<FString> Via;
  TMap<FStateKey, int32> Index;

  FRule &Rule(const TCHAR *Name) {
    for (TPair<FString, FRule> &Each : Out.Rules) {
      if (Each.Key == Name) {
        return Each.Value;
      }
    }
    return Out.Rules.Emplace_GetRef(Name, FRule()).Value;
  }
  TArray<FString> TraceTo(int32 At) const {
    TArray<FString> Trace;
    for (; At > 0; At = Parent[At]) {
      Trace.Insert(Via[At], 0);
    }
    return Trace;
  }
  // Counts the check, and on failure the violation with the actions that reach it.
  void Judge(const TCHAR *Name, bool bHolds, int32 At, const FString &Action, const FString &Where) {
    FRule &Each = Rule(Name);
    ++Each.Checked;
    if (bHolds) {
      return;
    }
    ++Each.Failed;
    if (Out.Violations.Num() < MaxViolations) {
      FViolation &Violation = Out.Violations.AddDefaulted_GetRef();
      Violation.Rule = Name;
      Violation.Where = Where;
      Violation.Trace = TraceTo(At);
      if (!Action.IsEmpty()) {
        Violation.Trace.Add(Action);
      }
    }
  }
};
} // namespace

int32 FCheck::Failed() const {
  int32 Count = 0;
  for (const TPair<FString, FRule> &Each : Rules) {
    Count += Each.Value.Failed;
  }
  return Count;
}

FString Refusal(const FConfig &Config) {
  if (Config.Thresholds.Num() == 0) {
    return TEXT("A wanted system needs at least one level threshold");
  }
  if (Config.MaxHeat <= 0.0 || Config.Margin < 0.0 || Config.Decay <= 0.0 || Config.Cooldown < 0.0) {
    return TEXT("maxHeat and decayPerSecond must be above 0, dropMargin and cooldownSeconds not below 0");
  }
  for (int32 Each = 0; Each < Config.Thresholds.Num(); ++Each) {
    const double Threshold = Config.Thresholds[Each];
    if (Threshold <= (Each == 0 ? Config.Margin : Config.Thresholds[Each - 1]) || Threshold > Config.MaxHeat) {
      return FString::Printf(TEXT("Threshold %d (%.2f) must rise above the one before (the first above dropMargin, or "
                                  "level 1 never falls) and stay within maxHeat"), Each + 1, Threshold);
    }
  }
  if (Config.Responses.Num() != Config.Thresholds.Num() + 1) {
    return FString::Printf(TEXT("responseUnits needs one count per level, level 0 first: %d"), Config.Thresholds.Num() + 1);
  }
  for (const FCrime &Crime : Config.Crimes) {
    if (Crime.Name.IsNone() || Crime.Heat <= 0.0) {
      return TEXT("Each crime needs a name and heat above 0");
    }
  }
  return Config.Crimes.Num() == 0 ? TEXT("A wanted system needs at least one crime") : FString();
}

FCheck Check(IMachine &Machine, const FConfig &Config, const FCheckSpec &Spec) {
  FCheck Out;
  FSearch Search{Out};
  for (const TCHAR *Name : {TEXT("bounds"), TEXT("band"), TEXT("unwitnessed"), TEXT("escalation"), TEXT("seen_holds"),
                            TEXT("decay"), TEXT("reachable"), TEXT("escape"), TEXT("response")}) {
    Search.Rule(Name);
  }
  const int32 Levels = Config.Thresholds.Num();
  const double Step = FMath::Max(Spec.StepSeconds, 0.01);
  const FString Advance = FString::Printf(TEXT("advance %.2f s"), Step);
  Search.States.Add(FState());
  Search.Parent.Add(INDEX_NONE);
  Search.Via.Add(FString());
  Search.Index.Add(KeyOf(FState()), 0);
  TArray<FCrime> BySeverity = Config.Crimes;
  BySeverity.StableSort([](const FCrime &A, const FCrime &B) { return A.Heat < B.Heat; });

  for (int32 At = 0; At < Search.States.Num(); ++At) {
    const FState From = Search.States[At];
    Out.Reached.AddUnique(From.Level);
    Search.Judge(TEXT("bounds"), From.Heat >= -Eps && From.Heat <= Config.MaxHeat + Eps && From.Level >= 0 &&
                                     From.Level <= Levels, At, FString(), Describe(From));
    const int32 Up = Reached(Config, From.Heat, -Eps), Down = Reached(Config, From.Heat, Config.Margin + Eps);
    Search.Judge(TEXT("band"), From.Level >= Up && From.Level <= Down, At, FString(),
                 FString::Printf(TEXT("%s: the heat calls for level %d to %d"), *Describe(From), Up, Down));
    int32 LastLevel = INDEX_NONE;
    double LastHeat = 0.0;
    // Each action from this state: the crimes seen and unseen (rising severity), sight gained and lost, time passing.
    for (int32 Action = 0; Action < BySeverity.Num() * 2 + 3; ++Action) {
      Machine.Set(From);
      FString Label;
      const int32 Crime = Action / 2;
      if (Crime < BySeverity.Num()) {
        const bool bWitnessed = Action % 2 == 0;
        Machine.Crime(BySeverity[Crime].Name, bWitnessed);
        Label = FString::Printf(TEXT("%s %s"), bWitnessed ? TEXT("crime") : TEXT("unwitnessed"), *BySeverity[Crime].Name.ToString());
      } else if (Action < BySeverity.Num() * 2 + 2) {
        const bool bSeen = Action == BySeverity.Num() * 2;
        Machine.Seen(bSeen);
        Label = bSeen ? TEXT("seen") : TEXT("unseen");
      } else {
        Machine.Advance(Step);
        Label = Advance;
      }
      const FState To = Canon(Machine.Get(), Config);
      ++Out.Transitions;
      const bool bSame = FMath::Abs(To.Heat - From.Heat) <= Eps && To.Level == From.Level;
      const FString Where = FString::Printf(TEXT("%s, then %s: %s"), *Describe(From), *Label, *Describe(To));
      // No flicker: a level holds while the heat is within DropMargin of its threshold.
      Search.Judge(TEXT("band"), To.Level >= FMath::Min(From.Level, Reached(Config, To.Heat, Config.Margin + Eps)), At,
                   Label, Where + TEXT(" (fell before the heat was dropMargin below its threshold)"));
      if (Crime < BySeverity.Num() && Action % 2 == 1) {
        Search.Judge(TEXT("unwitnessed"), bSame, At, Label, Where);
      } else if (Crime < BySeverity.Num()) {
        Search.Judge(TEXT("escalation"), To.Heat >= From.Heat - Eps && To.Level >= From.Level, At, Label, Where);
        // A worse crime (more heat) never leaves a lower level than a lesser one from the same state.
        if (LastLevel != INDEX_NONE) {
          Search.Judge(TEXT("escalation"), BySeverity[Crime].Heat <= LastHeat + Eps || To.Level >= LastLevel, At, Label,
                       FString::Printf(TEXT("%s: a worse crime gives level %d, a lesser one %d"), *Describe(From),
                                       To.Level, LastLevel));
        }
        LastLevel = To.Level;
        LastHeat = BySeverity[Crime].Heat;
      } else if (Label != Advance || From.bSeen) {
        Search.Judge(TEXT("seen_holds"), bSame, At, Label, Where);
      } else {
        Search.Judge(TEXT("decay"), To.Heat <= From.Heat + Eps && To.Level <= From.Level, At, Label, Where);
      }
      const FStateKey Key = KeyOf(To);
      if (!Search.Index.Contains(Key)) {
        if (Search.States.Num() >= Spec.MaxStates) {
          Out.bComplete = false;
          continue;
        }
        Search.Index.Add(Key, Search.States.Num());
        Search.States.Add(To);
        Search.Parent.Add(At);
        Search.Via.Add(Label);
      }
    }
  }
  Out.States = Search.States.Num();
  Out.Reached.Sort();
  for (int32 Level = 0; Level <= Levels; ++Level) {
    Search.Judge(TEXT("reachable"), Out.Reached.Contains(Level), 0, FString(),
                 FString::Printf(TEXT("level %d is never reached%s"), Level, Out.bComplete ? TEXT("") : TEXT(" (search cut short)")));
  }

  // Out of sight, time alone brings every state back to level 0: the cooldown, then the heat cooling at Decay.
  const int32 Bound = FMath::CeilToInt(Config.Cooldown / Step) + 3 +
                      (Config.Decay > 0.0 ? FMath::CeilToInt(Config.MaxHeat / (Config.Decay * Step)) : 0);
  TSet<FStateKey> Escapes;
  for (int32 At = 0; At < Search.States.Num(); ++At) {
    Machine.Set(Search.States[At]);
    Machine.Seen(false);
    TArray<FStateKey> Path;
    bool bOut = false;
    for (int32 Each = 0; Each <= Bound && !bOut; ++Each) {
      const FState Now = Canon(Machine.Get(), Config);
      const FStateKey Key = KeyOf(Now);
      bOut = Now.Level == 0 || Escapes.Contains(Key);
      Path.Add(Key);
      if (!bOut) {
        Machine.Advance(Step);
      }
    }
    if (bOut) {
      Escapes.Append(Path);
    }
    Search.Judge(TEXT("escape"), bOut, At, TEXT("unseen, then time passing"),
                 FString::Printf(TEXT("%s: still wanted %d steps out of sight later"), *Describe(Search.States[At]), Bound));
  }

  int32 Previous = 0;
  for (int32 Level = 0; Level <= Levels; ++Level) {
    int32 Units = 0;
    const bool bHas = Machine.Units(Level, Units);
    Search.Judge(TEXT("response"), bHas && Units >= Previous, 0, FString(),
                 bHas ? FString::Printf(TEXT("level %d calls %d responders, fewer than level %d's %d"), Level, Units, Level - 1, Previous)
                      : FString::Printf(TEXT("level %d has no response"), Level));
    Previous = bHas ? FMath::Max(Previous, Units) : Previous;
  }
  return Out;
}
} // namespace McpWanted
