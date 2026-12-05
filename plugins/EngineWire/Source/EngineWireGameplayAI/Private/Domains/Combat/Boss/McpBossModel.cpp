// Copyright (c) 2025 EngineWire Contributors
// The boss's model: its step and its hurt in the operations (and their order) of the compiled functions, and the
// encounter explored as a state machine: every state the boss reaches against a player who each step hits or not.
#include "Domains/Combat/Boss/McpBoss.h"

namespace McpBoss {
int32 FSpec::LoopSteps(int32 Phase) const {
  int32 Sum = 0;
  for (const FSlot &Slot : Phases[Phase].Loop) {
    const FAttack &A = Attacks[Slot.Attack];
    Sum += A.Tele + A.Active + A.Recovery + Slot.Idle;
  }
  return Sum;
}

FState Start(const FSpec &Spec) {
  FState S;
  S.Health = Spec.MaxHealth;
  S.Stage = static_cast<int32>(EStage::Transition);
  S.Left = FMath::Max(Spec.Phases[0].Transition, 1);
  return S;
}

namespace {
const FSlot &SlotOf(const FSpec &Spec, const FState &S) { return Spec.Phases[S.Phase].Loop[S.Slot]; }

// The telegraph of the slot's attack begins.
void Warn(const FSpec &Spec, FState &S) {
  const int32 Attack = SlotOf(Spec, S).Attack;
  S.Stage = static_cast<int32>(EStage::Telegraph);
  S.Left = Spec.Attacks[Attack].Tele;
  S.Warned = Attack;
}
} // namespace

void Step(const FSpec &Spec, FState &S) {
  S.Fired = -1;
  S.Warned = -1;
  S.bTurned = false;
  if (S.bDead) {
    return;
  }
  if (S.Stage != static_cast<int32>(EStage::Transition) && S.Phase + 1 < Spec.Phases.Num() && S.Health <= Spec.Phases[S.Phase + 1].Below * Spec.MaxHealth) {
    S.Phase = S.Phase + 1;
    S.Slot = 0;
    S.bTurned = true;
    if (Spec.Phases[S.Phase].Transition > 0) {
      S.Stage = static_cast<int32>(EStage::Transition);
      S.Left = Spec.Phases[S.Phase].Transition;
    } else {
      Warn(Spec, S);
    }
    return;
  }
  S.Left = S.Left - 1;
  if (S.Left > 0) {
    return;
  }
  const FSlot &Slot = SlotOf(Spec, S);
  const FAttack &A = Spec.Attacks[Slot.Attack];
  switch (static_cast<EStage>(S.Stage)) {
  case EStage::Transition:
    Warn(Spec, S);
    return;
  case EStage::Telegraph:
    S.Stage = static_cast<int32>(EStage::Active);
    S.Left = A.Active;
    S.Fired = Slot.Attack;
    return;
  case EStage::Active:
    S.Stage = static_cast<int32>(EStage::Recovery);
    S.Left = A.Recovery;
    return;
  default:
    if (S.Stage == static_cast<int32>(EStage::Recovery) && Slot.Idle > 0) {
      S.Stage = static_cast<int32>(EStage::Idle);
      S.Left = Slot.Idle;
      return;
    }
    S.Slot = (S.Slot + 1) % Spec.Phases[S.Phase].Loop.Num();
    Warn(Spec, S);
  }
}

void Hurt(const FSpec &Spec, double Damage, FState &S) {
  if (S.bDead || S.Stage == static_cast<int32>(EStage::Transition) || Damage <= 0.0) {
    return;
  }
  S.Health = FMath::Max(0.0, S.Health - Damage);
  S.bDead = S.Health <= 0.0;
}

bool Same(const FState &M, const FState &R, FString &OutWhy) {
  const TPair<bool, FString> Checks[] = {
      {FMath::Abs(M.Health - R.Health) < 1e-9, FString::Printf(TEXT("health %.6f, the model %.6f"), R.Health, M.Health)},
      {M.Phase == R.Phase && M.Slot == R.Slot, FString::Printf(TEXT("phase %d slot %d, the model phase %d slot %d"), R.Phase, R.Slot, M.Phase, M.Slot)},
      {M.Stage == R.Stage && M.Left == R.Left, FString::Printf(TEXT("stage %d with %d steps left, the model stage %d with %d"), R.Stage, R.Left, M.Stage, M.Left)},
      {M.bDead == R.bDead && M.bTurned == R.bTurned, FString::Printf(TEXT("dead %d turned %d, the model %d %d"), R.bDead, R.bTurned, M.bDead, M.bTurned)},
      {M.Fired == R.Fired && M.Warned == R.Warned, FString::Printf(TEXT("struck %d warned %d, the model %d %d"), R.Fired, R.Warned, M.Fired, M.Warned)},
  };
  for (const TPair<bool, FString> &Check : Checks) {
    if (!Check.Key) {
      OutWhy = Check.Value;
      return false;
    }
  }
  return true;
}

namespace {
// A state of the search: the boss's place in its fight, the hits it took, and whether its phase's loop was seen.
struct FNode {
  int32 Phase = 0, Slot = 0, Stage = 0, Left = 0, Hits = 0;
  bool bDead = false, bShown = false;
  // Every field whole: a placed boss's instance-edited arrays have no upper bound, and packed bit widths aliased states.
  using FKey = TTuple<int32, int32, int32, int32, int32, bool, bool>;
  FKey Key() const { return FKey(Phase, Slot, Stage, Left, Hits, bDead, bShown); }
};
} // namespace

FExplore Explore(const FSpec &Spec, double Hit, int32 MaxStates) {
  FExplore Out;
  Out.Reach.Init(-1, Spec.Phases.Num());
  const auto HealthOf = [&](int32 Hits) { return FMath::Max(0.0, Spec.MaxHealth - Hits * Hit); };
  TArray<FNode> Nodes;
  TArray<int32> Depth, Parent;
  TArray<TArray<int32>> Back; // who leads to each state
  TMap<FNode::FKey, int32> Index;
  const FState First = Start(Spec);
  Nodes.Add({0, 0, First.Stage, First.Left, 0, false, false});
  Depth.Add(0);
  Parent.Add(INDEX_NONE);
  Back.AddDefaulted();
  Index.Add(Nodes[0].Key(), 0);
  Out.bComplete = true;
  for (int32 Head = 0; Head < Nodes.Num(); ++Head) {
    const FNode At = Nodes[Head];
    Out.Reach[At.Phase] = Out.Reach[At.Phase] < 0 ? Depth[Head] : Out.Reach[At.Phase];
    Out.Kill = At.bDead && Out.Kill < 0 ? Depth[Head] : Out.Kill;
    for (int32 Swing = 0; Swing < 2; ++Swing) {
      FState S;
      S.Health = HealthOf(At.Hits);
      S.Phase = At.Phase;
      S.Slot = At.Slot;
      S.Stage = At.Stage;
      S.Left = At.Left;
      S.bDead = At.bDead;
      FNode To = At;
      if (Swing == 1) {
        const double Before = S.Health;
        Hurt(Spec, Hit, S);
        To.Hits += S.Health < Before ? 1 : 0;
        S.Health = HealthOf(To.Hits);
      }
      Step(Spec, S);
      To.Phase = S.Phase;
      To.Slot = S.Slot;
      To.Stage = S.Stage;
      To.Left = S.Left;
      To.bDead = S.bDead;
      To.bShown = !S.bTurned && (At.bShown || (S.Warned >= 0 && At.Stage != static_cast<int32>(EStage::Transition) && S.Slot == 0));
      if (S.bTurned && !At.bShown && Out.Skipped < 0) {
        Out.Skipped = At.Phase;
        Out.SkipSteps = Depth[Head] + 1;
        for (int32 I = Head; I != INDEX_NONE && Parent[I] != INDEX_NONE; I = Parent[I]) {
          if (Nodes[Parent[I]].Phase != Nodes[I].Phase) {
            Out.SkipTrace.Insert(Depth[I], 0);
          }
        }
        Out.SkipTrace.Add(Out.SkipSteps);
      }
      const FNode::FKey Key = To.Key();
      int32 *Found = Index.Find(Key);
      if (!Found) {
        if (Nodes.Num() >= MaxStates) {
          Out.bComplete = false;
          continue;
        }
        Found = &Index.Add(Key, Nodes.Num());
        Nodes.Add(To);
        Depth.Add(Depth[Head] + 1);
        Parent.Add(Head);
        Back.AddDefaulted();
      }
      Back[*Found].AddUnique(Head);
    }
  }
  // Backwards from every beaten state: whatever cannot reach one is stuck.
  TArray<bool> Reaches;
  Reaches.Init(false, Nodes.Num());
  TArray<int32> Queue;
  for (int32 I = 0; I < Nodes.Num(); ++I) {
    if (Nodes[I].bDead) {
      Reaches[I] = true;
      Queue.Add(I);
    }
  }
  for (int32 Head = 0; Head < Queue.Num(); ++Head) {
    for (const int32 From : Back[Queue[Head]]) {
      if (!Reaches[From]) {
        Reaches[From] = true;
        Queue.Add(From);
      }
    }
  }
  Out.States = Nodes.Num();
  Out.Stuck = Nodes.Num() - Queue.Num();
  return Out;
}
} // namespace McpBoss
