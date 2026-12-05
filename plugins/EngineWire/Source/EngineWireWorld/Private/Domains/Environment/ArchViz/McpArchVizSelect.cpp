// Copyright (c) 2025 EngineWire Contributors
// The views' first stage (plan E1, discrete): maximum coverage with no two near-duplicate shots, solved exactly by
// CP-SAT. A Boolean per candidate view (it is shown) and per sample (it is covered); a sample is covered only if a shown
// view frames it; at most MaxViews are shown; two views within SeparationCm of each other facing within SeparationDeg
// are never both shown. Each view shown is charged MinGain - 1/2 samples: minimise (2 MinGain - 1) views - 2 covered.
// In the best set, then, no view is shown for fewer than MinGain samples only it frames (dropping it would gain). Greedy coverage
// (within 1 - 1/e of the best for a plain cover) is the search's first hint, and the answer when CP-SAT cannot load.
#include "Domains/Environment/ArchViz/McpArchViz.h"

#include "Foundation/Solvers/CpSat/McpCpSat.h"

namespace McpArchViz {
namespace {
int32 Union(const TArray<TBitArray<>> &Sets, const TArray<int32> &Picks) {
  if (Sets.Num() == 0) {
    return 0;
  }
  TBitArray<> Covered(false, Sets[0].Num());
  for (const int32 Pick : Picks) {
    Covered.CombineWithBitwiseOR(Sets[Pick], EBitwiseOperatorFlags::MaxSize);
  }
  return Covered.CountSetBits();
}
} // namespace

TArray<TArray<int32>> Conflicts(const TArray<FPose> &Poses, double SeparationCm, double SeparationDeg) {
  TArray<TArray<int32>> Out;
  Out.SetNum(Poses.Num());
  for (int32 I = 0; I < Poses.Num(); ++I) {
    for (int32 J = I + 1; J < Poses.Num(); ++J) {
      if (FVector::Dist(Poses[I].Eye, Poses[J].Eye) < SeparationCm && FMath::Abs(FMath::FindDeltaAngleDegrees(Poses[I].Yaw, Poses[J].Yaw)) < SeparationDeg) {
        Out[I].Add(J);
        Out[J].Add(I);
      }
    }
  }
  return Out;
}

FPicks PickViews(const TArray<TBitArray<>> &Sets, const TArray<TArray<int32>> &Conflict, int32 MaxViews, int32 MinGain, double Seconds) {
  FPicks Out;
  const TArray<int32> Hint = Greedy(Sets, MaxViews, MinGain, &Conflict);
  Out.GreedyCovered = Union(Sets, Hint);
  Out.Views = Hint;
  Out.Covered = Out.GreedyCovered;
  Out.Solver = TEXT("greedy");
  if (Sets.Num() == 0 || !McpCpSat::Available(Out.Why)) {
    return Out;
  }
  const int32 NumSamples = Sets[0].Num();
  McpCpSat::FModel M;
  TArray<int32> X;
  for (int32 S = 0; S < Sets.Num(); ++S) {
    X.Add(M.NewBool());
  }
  TBitArray<> Hinted(false, NumSamples);
  for (const int32 Pick : Hint) {
    Hinted.CombineWithBitwiseOR(Sets[Pick], EBitwiseOperatorFlags::MaxSize);
    M.Hint(X[Pick], 1);
  }
  McpCpSat::FExpr Objective, Count;
  for (int32 S = 0; S < Sets.Num(); ++S) {
    Count.Add(X[S], 1);
    Objective.Add(X[S], 2 * int64(FMath::Max(MinGain, 1)) - 1);
    for (const int32 Other : Conflict.IsValidIndex(S) ? Conflict[S] : TArray<int32>()) {
      if (Other > S) {
        M.AtMostOne({X[S], X[Other]});
      }
    }
  }
  M.Linear(Count, 0, FMath::Max(MaxViews, 0));
  for (int32 P = 0; P < NumSamples; ++P) {
    TArray<int32> By;
    for (int32 S = 0; S < Sets.Num(); ++S) {
      if (Sets[S][P]) {
        By.Add(X[S]);
      }
    }
    if (By.Num() == 0) {
      continue; // no view frames it: it cannot count
    }
    const int32 Y = M.NewBool();
    By.Add(McpCpSat::Not(Y));
    M.BoolOr(By);
    Objective.Add(Y, -2);
    M.Hint(Y, Hinted[P] ? 1 : 0);
  }
  M.Minimize(Objective);
  McpCpSat::FParams Params;
  Params.Seconds = FMath::Clamp(Seconds, 0.1, 120.0);
  const McpCpSat::FResult R = McpCpSat::Solve(M, Params);
  Out.Seconds = R.WallSeconds;
  if (!R.HasSolution()) {
    Out.Why = FString::Printf(TEXT("CP-SAT answered %s"), McpCpSat::StatusName(R.Status));
    return Out;
  }
  TArray<int32> Solved;
  for (int32 S = 0; S < Sets.Num(); ++S) {
    if (R.True(X[S])) {
      Solved.Add(S);
    }
  }
  // The solver's set, in the order greedy would show it: each next the one adding most.
  Out.Views.Reset();
  TArray<int32> Left = Solved;
  TBitArray<> Covered(false, NumSamples);
  while (Left.Num() > 0) {
    int32 Best = 0, BestGain = -1;
    for (int32 K = 0; K < Left.Num(); ++K) {
      TBitArray<> Open = Covered;
      Open.BitwiseNOT();
      const int32 Gain = TBitArray<>::BitwiseAND(Sets[Left[K]], Open, EBitwiseOperatorFlags::MinSize).CountSetBits();
      if (Gain > BestGain) {
        Best = K;
        BestGain = Gain;
      }
    }
    Out.Views.Add(Left[Best]);
    Covered.CombineWithBitwiseOR(Sets[Left[Best]], EBitwiseOperatorFlags::MaxSize);
    Left.RemoveAt(Best);
  }
  Out.Covered = Covered.CountSetBits();
  Out.bOptimal = R.Status == McpCpSat::EStatus::Optimal;
  Out.Objective = R.Objective;
  Out.Bound = R.Bound;
  Out.Solver = TEXT("cp-sat");
  Out.Why.Reset();
  return Out;
}
} // namespace McpArchViz
