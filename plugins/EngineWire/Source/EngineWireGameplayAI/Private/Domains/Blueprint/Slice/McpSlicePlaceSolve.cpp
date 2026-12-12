// Copyright (c) 2025 EngineWire Contributors
// The slice's items laid by CP-SAT and checked by McpLockKey (McpSlicePlace.h): each item takes one spot of its domain,
// the items and what stays put lie a spacing apart (no two boxes Spacing wide overlap), at least one key of each type
// stands where the player reaches with that type's doors shut, and the moves are as short as they can be (an item
// asked far: as far from the start). Every layout CP-SAT returns is played by the exact lock-and-key search; one that
// leaves a goal or treasure unreached or soft-locks the player is cut (some item takes another room) and solved again.
#include "Domains/Blueprint/Slice/McpSlicePlace.h"

#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"

namespace McpSlice {
namespace Place {
namespace {
using McpCpSat::FExpr;

bool Plays(const McpLockKey::FResult &Play) {
  return Play.Error.IsEmpty() && Play.bExhausted && !Play.bSoftLock && !Play.GoalReached.Contains(false);
}

int64 Distance(const FIntVector &A, const FIntVector &B) { return FMath::RoundToInt64(FVector(A - B).Size() / 10.0); }
} // namespace

TArray<bool> Reachable(const McpLockKey::FProblem &Level, int32 ShutType) {
  TArray<bool> Seen;
  Seen.Init(false, Level.NumRooms);
  TArray<int32> Queue = {Level.Start};
  Seen[Level.Start] = true;
  const auto Visit = [&](int32 Room) {
    if (!Seen[Room]) {
      Seen[Room] = true;
      Queue.Add(Room);
    }
  };
  for (int32 Head = 0; Head < Queue.Num(); ++Head) {
    const int32 Room = Queue[Head];
    for (const McpLockKey::FPassage &P : Level.Passages) {
      if (P.From == Room) Visit(P.To);
    }
    for (const McpLockKey::FLock &L : Level.Locks) {
      if (L.KeyType == ShutType) continue;
      if (L.A == Room) Visit(L.B);
      if (L.B == Room) Visit(L.A);
    }
  }
  return Seen;
}

FOutput Solve(const FInput &In) {
  FOutput Out;
  const double Began = FPlatformTime::Seconds();
  const int64 Half = FMath::RoundToInt64(0.5 * In.Spacing), Size = 2 * Half;
  // The rooms each key type's first door can be opened from: reached with every door of that type shut.
  TMap<int32, TArray<bool>> Before;
  for (const McpLockKey::FLock &L : In.Level.Locks) {
    if (!Before.Contains(L.KeyType)) Before.Add(L.KeyType, Reachable(In.Level, L.KeyType));
  }
  TArray<TArray<TPair<int32, int32>>> Cuts; // each: (item, room) pairs that may not all hold
  TArray<int32> Hint;
  McpCpSat::FParams Params;
  Params.Seed = In.Seed;
  Params.Workers = FMath::Clamp(FPlatformMisc::NumberOfCoresIncludingHyperthreads(), 1, 8);
  for (;;) {
    McpCpSat::FModel M;
    TArray<TArray<int32>> Bools;
    TArray<TMap<int32, int32>> RoomOf; // per item: room -> its literal
    TArray<int32> Xs, Ys;
    FExpr Cost;
    for (int32 I = 0; I < In.Items.Num(); ++I) {
      const FItem &Item = In.Items[I];
      TArray<int32> &B = Bools.AddDefaulted_GetRef();
      TMap<int32, FExpr> Sums;
      FExpr X = FExpr::Const(-Half), Y = FExpr::Const(-Half);
      for (const int32 S : Item.Domain) {
        const int32 L = M.NewBool();
        B.Add(L);
        const FSpot &Spot = In.Spots[S];
        X.Add(L, Spot.At.X);
        Y.Add(L, Spot.At.Y);
        Sums.FindOrAdd(Spot.Room).Add(L, 1);
        Cost.Add(L, Item.bFar ? -Distance(Spot.At, In.Start) : Distance(Spot.At, Item.Home));
        if (Hint.IsValidIndex(I)) M.Hint(L, Hint[I] == S ? 1 : 0);
      }
      M.ExactlyOne(B);
      TMap<int32, int32> &Rooms = RoomOf.AddDefaulted_GetRef();
      for (TPair<int32, FExpr> &Sum : Sums) {
        const int32 R = M.NewBool();
        M.Linear(Sum.Value.Add(R, -1), 0, 0);
        Rooms.Add(Sum.Key, R);
      }
      if (Size > 0) {
        // An interval's start is one variable: the item's corner, held to the spot it takes.
        int64 Lo = MAX_int64, Hi = MIN_int64, LoY = MAX_int64, HiY = MIN_int64;
        for (const int32 S : Item.Domain) {
          Lo = FMath::Min<int64>(Lo, In.Spots[S].At.X);
          Hi = FMath::Max<int64>(Hi, In.Spots[S].At.X);
          LoY = FMath::Min<int64>(LoY, In.Spots[S].At.Y);
          HiY = FMath::Max<int64>(HiY, In.Spots[S].At.Y);
        }
        const int32 Cx = M.NewInt(Lo - Half, Hi - Half), Cy = M.NewInt(LoY - Half, HiY - Half);
        M.Linear(X.Add(Cx, -1), 0, 0);
        M.Linear(Y.Add(Cy, -1), 0, 0);
        Xs.Add(M.Interval(FExpr::Var(Cx), Size));
        Ys.Add(M.Interval(FExpr::Var(Cy), Size));
      }
    }
    for (const FFixed &F : In.Fixed) {
      if (Size <= 0) break;
      Xs.Add(M.Interval(FExpr::Const(F.At.X - Half), Size));
      Ys.Add(M.Interval(FExpr::Const(F.At.Y - Half), Size));
    }
    if (Xs.Num() > 1) M.NoOverlap2D(Xs, Ys);
    // Some key of each door type where the player stands with those doors shut, unless one that stays put is there.
    for (const TPair<int32, TArray<bool>> &Type : Before) {
      if (In.Fixed.ContainsByPredicate([&](const FFixed &F) { return F.KeyType == Type.Key && Type.Value[F.Room]; })) continue;
      TArray<int32> Ways;
      for (int32 I = 0; I < In.Items.Num(); ++I) {
        if (In.Items[I].Kind != EKindOf::Key || In.Items[I].KeyType != Type.Key) continue;
        for (const TPair<int32, int32> &Room : RoomOf[I]) {
          if (Type.Value[Room.Key]) Ways.Add(Room.Value);
        }
      }
      M.BoolOr(Ways);
    }
    for (const TArray<TPair<int32, int32>> &Cut : Cuts) {
      TArray<int32> Ways;
      for (const TPair<int32, int32> &Pair : Cut) {
        if (const int32 *L = RoomOf[Pair.Key].Find(Pair.Value)) Ways.Add(-*L - 1);
      }
      M.BoolOr(Ways);
    }
    M.Minimize(Cost);
    Params.Seconds = Began + In.Budget - FPlatformTime::Seconds();
    if (Params.Seconds < 0.05) {
      Out.Why = FString::Printf(TEXT("no layout played within %.1f s (%d cuts)"), In.Budget, Out.Cuts);
      break;
    }
    const McpCpSat::FResult R = McpCpSat::Solve(M, Params);
    if (!R.HasSolution()) {
      Out.bInfeasible = R.Status == McpCpSat::EStatus::Infeasible;
      Out.Why = Out.bInfeasible ? (Out.Cuts > 0 ? FString::Printf(TEXT("every layout the relations allow leaves a goal unreached or soft-locks the player (%d tried)"), Out.Cuts)
                                                : FString(TEXT("no layout keeps every relation, the spacing, and a key of each door type before its doors")))
                                : R.Status == McpCpSat::EStatus::Unknown ? FString::Printf(TEXT("no layout found within %.1f s"), In.Budget)
                                                                          : FString::Printf(TEXT("CP-SAT answered %s: %s"), McpCpSat::StatusName(R.Status), *R.Why);
      break;
    }
    Out.Chosen.Reset();
    for (int32 I = 0; I < In.Items.Num(); ++I) {
      int32 Chosen = In.Items[I].Domain[0];
      for (int32 K = 0; K < Bools[I].Num(); ++K) Chosen = R.True(Bools[I][K]) ? In.Items[I].Domain[K] : Chosen;
      Out.Chosen.Add(Chosen);
    }
    Hint = Out.Chosen;
    // The play of this layout: every key, goal and treasure in the room it stands in.
    McpLockKey::FProblem Level = In.Level;
    for (const FFixed &F : In.Fixed) {
      if (F.KeyType != INDEX_NONE) Level.Keys.Add({F.Room, F.KeyType});
      else Level.Goals.Add(F.Room);
    }
    TArray<TPair<int32, int32>> Cut;
    for (int32 I = 0; I < In.Items.Num(); ++I) {
      const int32 Room = In.Spots[Out.Chosen[I]].Room;
      if (In.Items[I].Kind == EKindOf::Key) Level.Keys.Add({Room, In.Items[I].KeyType});
      else Level.Goals.Add(Room);
      Cut.Add({I, Room});
    }
    Out.Play = McpLockKey::Solve(Level);
    if (!Out.Play.Error.IsEmpty()) {
      Out.Why = Out.Play.Error;
      break;
    }
    if (Plays(Out.Play)) {
      Out.bPlaced = true;
      Out.bOptimal = R.Status == McpCpSat::EStatus::Optimal;
      break;
    }
    if (Cut.Num() == 0) {
      Out.Why = TEXT("the items that stay put leave a goal unreached or soft-lock the player, and nothing is placed");
      break;
    }
    Cuts.Add(MoveTemp(Cut));
    ++Out.Cuts;
  }
  Out.Seconds = FPlatformTime::Seconds() - Began;
  return Out;
}
} // namespace Place
} // namespace McpSlice
