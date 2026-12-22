// Copyright (c) 2025 EngineWire Contributors
// The cover query as the engine runs it, and the squad's best assignment.
//
// The engine sorts a query's tests (EnvQueryManager, FAllMatching): filters before scores, cheaper first, stable. In a
// single-result run the most expensive filter (here the cover trace) is moved to the end and run as the final
// condition: the items are sorted by the scores so far and the first that passes it is the answer, its score as
// summed. A scoring test normalizes its raw values over the items still valid when it runs (Absolute normalization:
// the low end starts at 0), weights them, and adds them; an all-matching run then normalizes the sums the same way.
// All of it in float, as the engine keeps it.
#include "Domains/AI/Tactics/McpTactics.h"

namespace McpTactics {
namespace {
enum class EEquation { Linear, Inverse };

// One scoring test over the valid items: what NormalizeItemScores adds to each.
void Score(const TArray<bool> &Valid, const TArray<float> &Values, float Weight, EEquation Equation, TArray<float> &Sums) {
  float Min = 0, Max = -BIG_NUMBER;
  for (int32 I = 0; I < Values.Num(); ++I) {
    if (Valid[I]) {
      Min = FMath::Min(Min, Values[I]);
      Max = FMath::Max(Max, Values[I]);
    }
  }
  if (Min == Max) {
    return;
  }
  const float Span = Max - Min; // Max > Min here (equal returned above)
  const float AbsWeight = FMath::Abs(Weight);
  for (int32 I = 0; I < Values.Num(); ++I) {
    if (!Valid[I]) {
      continue;
    }
    const float Clamped = FMath::Clamp(Values[I], Min, Max);
    const float Normalized = Weight >= 0 ? 1.f - FMath::Abs(Max - Clamped) / Span : FMath::Abs(Max - Clamped) / Span;
    Sums[I] += AbsWeight * (Equation == EEquation::Linear ? Normalized : 1.f - Normalized);
  }
}

bool Cheap(const FSpec &Spec, const FRaw &R, bool bWithClaims) {
  if (!(R.Move <= float(Spec.MaxMove)) || !(R.Threat >= float(Spec.MinThreat) && R.Threat <= float(Spec.MaxThreat))) {
    return false;
  }
  if (Spec.bAdvanceQuery && (!(R.Move >= float(Spec.BoundMin)) || !(R.Forward >= float(Spec.AdvanceCone)))) {
    return false;
  }
  for (const float D : bWithClaims ? R.Claims : TArray<float>()) {
    if (!(D >= float(Spec.Spacing))) {
      return false;
    }
  }
  return true;
}
} // namespace

FSpec AdvanceSpec(const FSpec &Spec) {
  FSpec Out = Spec;
  Out.MaxMove = Spec.BoundMove;
  Out.bAdvanceQuery = true;
  return Out;
}

bool Passes(const FSpec &Spec, const FRaw &Item, bool bWithClaims) { return Cheap(Spec, Item, bWithClaims) && Item.bCovered; }

void FireStep(const FSpec &Spec, bool bSuppress, double Now, FFire &State) {
  if (bSuppress && !State.bWas) {
    State.Since = Now;
  }
  State.bWas = bSuppress;
  const double Cycle = Spec.SuppressBurst + Spec.SuppressPause;
  State.bFiring = bSuppress && (Cycle != 0.0 ? FMath::Fmod(Now - State.Since, Cycle) : 0.0) < Spec.SuppressBurst;
}

bool CrouchStep(const FSpec &Spec, int32 Order, double Speed, bool bFiring) {
  return Spec.bCrouchInCover && Order > 0 && Speed < Spec.RestSpeed && !bFiring;
}

TArray<FScored> Evaluate(const FSpec &Spec, const TArray<FRaw> &Items, EMode Mode) {
  const int32 N = Items.Num();
  TArray<bool> Valid;
  TArray<float> Sums, Move, Dot, Peek, Threat;
  Valid.SetNum(N);
  Sums.SetNumZeroed(N);
  for (int32 I = 0; I < N; ++I) {
    // An all-matching run filters on cover before scoring; a single-result run after.
    Valid[I] = Cheap(Spec, Items[I], true) && (Mode == EMode::Single || Items[I].bCovered);
    Move.Add(Items[I].Move);
    Dot.Add(Items[I].Dot);
    Threat.Add(Items[I].Threat);
    Peek.Add(Items[I].bPeek ? 1.f : 0.f);
  }
  Score(Valid, Move, float(Spec.MoveWeight), EEquation::Inverse, Sums);
  Score(Valid, Dot, float(Spec.FlankWeight), EEquation::Inverse, Sums);
  if (Spec.bAdvanceQuery) {
    Score(Valid, Threat, float(Spec.AdvanceWeight), EEquation::Inverse, Sums); // a cheap distance test: sorted before the peek trace
  }
  Score(Valid, Peek, float(Spec.PeekWeight), EEquation::Linear, Sums);
  TArray<FScored> Out;
  for (int32 I = 0; I < N; ++I) {
    if (Valid[I] && (Mode == EMode::All || Items[I].bCovered)) {
      Out.Add({I, Sums[I]});
    }
  }
  Out.StableSort([](const FScored &A, const FScored &B) { return A.Score > B.Score; });
  if (Mode == EMode::Single) {
    if (Out.Num() > 1) {
      Out.SetNum(1);
    }
    return Out;
  }
  // FEnvQueryInstance::NormalizeScores.
  float Min = 0, Max = -BIG_NUMBER;
  for (const FScored &S : Out) {
    Min = FMath::Min(Min, S.Score);
    Max = FMath::Max(Max, S.Score);
  }
  for (FScored &S : Out) {
    S.Score = Min == Max ? (Min == 0.f ? 0.f : 1.f) : (S.Score - Min) / (Max - Min);
  }
  return Out;
}

namespace {
constexpr double Penalty = 1e7; // a soldier left without cover

struct FSearch {
  const FSquad &Squad;
  int64 Budget;
  TArray<int32> Order;                  // soldiers, fewest options first
  TArray<TArray<int32>> Options;        // per soldier, its points by cost
  TArray<double> Least;                 // per position in Order, the least it can add from there on
  TArray<int32> Pick, Best;
  double BestCost = TNumericLimits<double>::Max();
  int64 Nodes = 0;

  bool Clear(int32 Point) const {
    for (const int32 P : Pick) {
      if (P == Point || (P != INDEX_NONE && FVector::Dist(Squad.Points[P], Squad.Points[Point]) < Squad.Spacing)) {
        return false;
      }
    }
    return true;
  }
  void Go(int32 Depth, double Cost) {
    if (++Nodes > Budget || Cost + Least[Depth] >= BestCost) {
      return;
    }
    if (Depth == Order.Num()) {
      BestCost = Cost;
      Best = Pick;
      return;
    }
    const int32 M = Order[Depth];
    for (const int32 P : Options[M]) {
      if (Clear(P)) {
        Pick[M] = P;
        Go(Depth + 1, Cost + Squad.Cost[M][P]);
        Pick[M] = INDEX_NONE;
      }
    }
    Go(Depth + 1, Cost + Penalty);
  }
};
} // namespace

FAssignment Assign(const FSquad &Squad, int64 Budget) {
  FSearch S{Squad, Budget};
  const int32 M = Squad.Cost.Num();
  S.Options.SetNum(M);
  for (int32 I = 0; I < M; ++I) {
    for (int32 P = 0; P < Squad.Points.Num(); ++P) {
      if (Squad.Cost[I].IsValidIndex(P) && Squad.Cost[I][P] >= 0) {
        S.Options[I].Add(P);
      }
    }
    S.Options[I].StableSort([&](int32 A, int32 B) { return Squad.Cost[I][A] < Squad.Cost[I][B]; }); // ties in point order, as the soldier's search keeps them
    S.Order.Add(I);
  }
  S.Order.StableSort([&](int32 A, int32 B) { return S.Options[A].Num() < S.Options[B].Num(); });
  S.Least.SetNumZeroed(M + 1);
  for (int32 D = M - 1; D >= 0; --D) {
    const TArray<int32> &O = S.Options[S.Order[D]];
    S.Least[D] = S.Least[D + 1] + (O.Num() > 0 ? Squad.Cost[S.Order[D]][O[0]] : Penalty);
  }
  S.Pick.Init(INDEX_NONE, M);
  S.Best = S.Pick;
  S.Go(0, 0);
  FAssignment Out;
  Out.Pick = S.Best;
  Out.Nodes = S.Nodes;
  Out.bProved = S.Nodes <= Budget;
  for (int32 I = 0; I < M; ++I) {
    if (Out.Pick[I] != INDEX_NONE) {
      ++Out.Covered;
      Out.Total += Squad.Cost[I][Out.Pick[I]];
    }
  }
  return Out;
}
} // namespace McpTactics
