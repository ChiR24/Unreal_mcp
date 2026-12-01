// Copyright (c) 2025 EngineWire Contributors
// The squad planner's model: a small general HTN planner (tasks, methods with a precondition and a decomposition,
// primitive operators that change the state), and the fire-and-maneuver domain in it. The soldier's TacticsDecide
// graph is this domain compiled to straight-line Blueprint code; the audit holds one to the other.
#include "Domains/AI/Tactics/McpTacticsPlan.h"

namespace McpTactics {
namespace {
// The planner's state: the orders so far and which soldiers a task has ordered.
struct FWorking {
  const FSquadState *Squad = nullptr;
  TArray<int32> Orders;
  TArray<bool> Tasked;
};

namespace Htn {
struct FTask {
  int32 Kind = 0;
  int32 Arg = 0;
};
struct FMethod {
  const TCHAR *Name;
  TFunction<bool(const FWorking &, int32)> Pre;
  TFunction<TArray<FTask>(const FWorking &, int32)> Expand;
};
// A task kind is compound (methods) or primitive (an operator that fails when it cannot apply).
struct FDomain {
  TArray<TArray<FMethod>> Methods;
  TArray<TFunction<bool(FWorking &, int32)>> Apply;
};

// Total-order forward decomposition: the first task of the agenda is applied (primitive) or replaced by the subtasks
// of the first method whose precondition holds and whose remainder plans; a failed remainder restores the state and
// tries the next method.
bool Seek(const FDomain &D, TArray<FTask> Agenda, FWorking &State, FPlan &Out) {
  if (Agenda.Num() == 0) {
    return true;
  }
  const FTask Task = Agenda[0];
  Agenda.RemoveAt(0);
  if (D.Methods[Task.Kind].Num() == 0) {
    const FWorking Before = State;
    if (D.Apply[Task.Kind](State, Task.Arg) && Seek(D, Agenda, State, Out)) {
      return true;
    }
    State = Before;
    return false;
  }
  for (const FMethod &M : D.Methods[Task.Kind]) {
    if (!M.Pre(State, Task.Arg)) {
      continue;
    }
    const FWorking Before = State;
    const int32 Mark = Out.Chosen.Num();
    Out.Chosen.Add(FString::Printf(TEXT("%s(%d)"), M.Name, Task.Arg));
    TArray<FTask> Next = M.Expand(State, Task.Arg);
    Next.Append(Agenda);
    if (Seek(D, Next, State, Out)) {
      return true;
    }
    State = Before;
    Out.Chosen.SetNum(Mark);
    ++Out.Backtracks;
  }
  return false;
}
} // namespace Htn

enum EKind : int32 { Engage, Moves, Escort, Overwatch, Bound, More, TakeCover, Suppress, Advance, Recall, Rest, Kinds };

bool Free(const FWorking &W, int32 I) { return !W.Squad->Moving[I] && !W.Tasked[I]; }
bool Exposed(const FWorking &W, int32 I) { return !W.Squad->Moving[I] && !W.Squad->Hidden[I]; }
bool Advancing(const FWorking &W, int32 I) { return W.Squad->Moving[I] && W.Squad->Now[I] == int32(EOrder::Advance); }
int32 CountOf(const FWorking &W, bool (*Test)(const FWorking &, int32)) {
  int32 N = 0;
  for (int32 I = 0; I < W.Squad->Num(); ++I) {
    N += Test(W, I) ? 1 : 0;
  }
  return N;
}
// The free soldier nearest the threat that can suppress it (ties: the first), or INDEX_NONE.
int32 Nearest(const FWorking &W) {
  int32 Best = INDEX_NONE;
  for (int32 I = 0; I < W.Squad->Num(); ++I) {
    if (Free(W, I) && W.Squad->Hidden[I] && W.Squad->Peek[I] && (Best == INDEX_NONE || W.Squad->Dist[I] < W.Squad->Dist[Best])) {
      Best = I;
    }
  }
  return Best;
}
// The free soldier farthest from the threat past Beyond (ties: the first), or INDEX_NONE.
int32 Farthest(const FWorking &W, double Beyond) {
  int32 Best = INDEX_NONE;
  for (int32 I = 0; I < W.Squad->Num(); ++I) {
    if (Free(W, I) && W.Squad->Dist[I] > Beyond && (Best == INDEX_NONE || W.Squad->Dist[I] > W.Squad->Dist[Best])) {
      Best = I;
    }
  }
  return Best;
}
bool Order(FWorking &W, int32 I, EOrder O) {
  if (!W.Orders.IsValidIndex(I)) {
    return false;
  }
  W.Orders[I] = int32(O);
  W.Tasked[I] = true;
  return true;
}

Htn::FDomain SquadDomain(const FSpec &S) {
  using Htn::FTask;
  Htn::FDomain D;
  D.Methods.SetNum(Kinds);
  D.Apply.SetNum(Kinds);
  const auto Always = [](const FWorking &, int32) { return true; };
  const int32 K = S.Overwatch;
  const double Far = S.Engage;
  D.Methods[EKind::Engage] = {{TEXT("Engage"), Always, [](const FWorking &, int32) { return TArray<FTask>{{Moves, 0}, {Rest, 0}}; }}};
  D.Methods[EKind::Moves] = {
      {TEXT("Recover"), [](const FWorking &W, int32) { return CountOf(W, Exposed) > 0; }, [](const FWorking &, int32) { return TArray<FTask>{{TakeCover, 0}, {Escort, 0}}; }},
      {TEXT("Advance"),
       [&S, Far](const FWorking &W, int32) { return S.MaxBounders - CountOf(W, Advancing) >= 1 && Farthest(W, Far) != INDEX_NONE; },
       [&S, K](const FWorking &W, int32) { return TArray<FTask>{{Overwatch, K}, {Bound, S.MaxBounders - CountOf(W, Advancing)}}; }},
      {TEXT("Hold"), Always, [](const FWorking &, int32) { return TArray<FTask>{{Escort, 0}}; }},
  };
  // Those already advancing: guarded by K watchers, else recalled (after a Recover too, so no bound goes on unwatched).
  D.Methods[EKind::Escort] = {
      {TEXT("Guard"), [](const FWorking &W, int32) { return CountOf(W, Advancing) > 0; }, [K](const FWorking &, int32) { return TArray<FTask>{{Overwatch, K}}; }},
      {TEXT("Recall"), [](const FWorking &W, int32) { return CountOf(W, Advancing) > 0; }, [](const FWorking &, int32) { return TArray<FTask>{{Recall, 0}}; }},
      {TEXT("Steady"), Always, [](const FWorking &, int32) { return TArray<FTask>{}; }},
  };
  D.Methods[EKind::Overwatch] = {
      {TEXT("Covered"), [](const FWorking &, int32 Left) { return Left <= 0; }, [](const FWorking &, int32) { return TArray<FTask>{}; }},
      {TEXT("Watch"), [](const FWorking &W, int32 Left) { return Left > 0 && Nearest(W) != INDEX_NONE; },
       [](const FWorking &W, int32 Left) { return TArray<FTask>{{Suppress, Nearest(W)}, {Overwatch, Left - 1}}; }},
  };
  D.Methods[EKind::Bound] = {{TEXT("Bound"), [Far](const FWorking &W, int32 Left) { return Left >= 1 && Farthest(W, Far) != INDEX_NONE; },
                              [Far](const FWorking &W, int32 Left) { return TArray<FTask>{{Advance, Farthest(W, Far)}, {More, Left - 1}}; }}};
  D.Methods[EKind::More] = {
      {TEXT("More"), [Far](const FWorking &W, int32 Left) { return Left >= 1 && Farthest(W, Far) != INDEX_NONE; },
       [Far](const FWorking &W, int32 Left) { return TArray<FTask>{{Advance, Farthest(W, Far)}, {More, Left - 1}}; }},
      {TEXT("Enough"), Always, [](const FWorking &, int32) { return TArray<FTask>{}; }},
  };
  D.Apply[TakeCover] = [](FWorking &W, int32) {
    for (int32 I = 0; I < W.Squad->Num(); ++I) {
      if (Exposed(W, I)) {
        Order(W, I, EOrder::Cover);
      }
    }
    return true;
  };
  D.Apply[Suppress] = [](FWorking &W, int32 I) { return Order(W, I, EOrder::Suppress); };
  D.Apply[Advance] = [](FWorking &W, int32 I) { return Order(W, I, EOrder::Advance); };
  D.Apply[Recall] = [](FWorking &W, int32) {
    for (int32 I = 0; I < W.Squad->Num(); ++I) {
      if (Advancing(W, I)) {
        W.Orders[I] = int32(EOrder::Cover);
      }
    }
    return true;
  };
  D.Apply[Rest] = [](FWorking &W, int32) {
    for (int32 I = 0; I < W.Squad->Num(); ++I) {
      if (Free(W, I)) {
        W.Orders[I] = int32(W.Squad->Hidden[I] && W.Squad->Peek[I] ? EOrder::Suppress : EOrder::Hold);
      }
    }
    return true;
  };
  return D;
}
} // namespace

const TCHAR *OrderName(int32 Order) {
  switch (Order) {
  case int32(EOrder::Cover):
    return TEXT("cover");
  case int32(EOrder::Advance):
    return TEXT("advance");
  case int32(EOrder::Suppress):
    return TEXT("suppress");
  default:
    return TEXT("hold");
  }
}

FPlan Plan(const FSpec &Spec, const FSquadState &State) {
  FPlan Out;
  if (!State.Valid()) {
    return Out;
  }
  FWorking W;
  W.Squad = &State;
  W.Orders = State.Now;
  W.Tasked.Init(false, State.Num());
  const Htn::FDomain Domain = SquadDomain(Spec);
  // Engage always plans: Steady and Rest always apply.
  Htn::Seek(Domain, {{Engage, 0}}, W, Out);
  Out.Orders = W.Orders;
  return Out;
}
} // namespace McpTactics
