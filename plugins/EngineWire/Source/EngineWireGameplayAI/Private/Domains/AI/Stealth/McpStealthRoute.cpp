// Copyright (c) 2025 EngineWire Contributors
// The hidden route: the nav mesh sampled on a grid of cells, and a breadth-first search over (cell, time step) in
// which each step a crouching player stays or moves to a neighbouring cell joined to it on the nav mesh, every state
// is out of every guard's sight at its time (the light it is in counted), and no guard hears a step it moves. The guards' cones are widened by a margin for the search, so that
// the route keeps clear of their edges between steps; the first route to reach the goal is the earliest. It is then
// replayed at 10 Hz through each guard's exact model, which says whether the guards stayed unaware.
#include "Domains/AI/Stealth/McpStealthWorld.h"

#include "HAL/PlatformTime.h"

#include "Engine/World.h"
#include "NavigationSystem.h"

namespace McpStealth {
namespace {
constexpr int32 MaxCells = 40000, MaxStates = 4000000;
const FIntPoint Moves[5] = {FIntPoint(0, 0), FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)};

struct FGrid {
  FVector Min;
  double Cell = 50;
  int32 NX = 0, NY = 0;
  TArray<FVector> Points;
  TArray<bool> Walkable;
  TArray<uint8> Joined; // bit m: joined to the neighbour of Moves[m]
  int32 Index(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < NX && Y < NY ? Y * NX + X : INDEX_NONE; }
  int32 CellAt(const FVector &P) const { return Index(FMath::FloorToInt((P.X - Min.X) / Cell), FMath::FloorToInt((P.Y - Min.Y) / Cell)); }
};

FGrid Sample(UWorld &World, const FBox &Area, double Cell, double Z) {
  FGrid G;
  const FVector Size = Area.GetSize();
  G.Cell = FMath::Max(Cell, FMath::Sqrt(Size.X * Size.Y / MaxCells) + 1.0);
  G.Min = Area.Min;
  G.NX = FMath::Max(1, FMath::CeilToInt(Size.X / G.Cell));
  G.NY = FMath::Max(1, FMath::CeilToInt(Size.Y / G.Cell));
  G.Points.SetNum(G.NX * G.NY);
  G.Walkable.Init(false, G.NX * G.NY);
  G.Joined.Init(0, G.NX * G.NY);
  UNavigationSystemV1 *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
  if (!Nav) {
    return G;
  }
  const FVector Extent(G.Cell * 0.5, G.Cell * 0.5, 400.0);
  for (int32 Y = 0; Y < G.NY; ++Y) {
    for (int32 X = 0; X < G.NX; ++X) {
      const FVector Centre(G.Min.X + (X + 0.5) * G.Cell, G.Min.Y + (Y + 0.5) * G.Cell, Z);
      FNavLocation Hit;
      const int32 C = G.Index(X, Y);
      G.Walkable[C] = Nav->ProjectPointToNavigation(Centre, Hit, Extent) && FMath::Abs(Hit.Location.X - Centre.X) <= G.Cell * 0.5 &&
                      FMath::Abs(Hit.Location.Y - Centre.Y) <= G.Cell * 0.5;
      G.Points[C] = G.Walkable[C] ? Hit.Location : Centre;
    }
  }
  for (int32 C = 0; C < G.Points.Num(); ++C) {
    for (int32 M = 1; M < 5 && G.Walkable[C]; M += 2) { // +X and +Y; the reverse joins are set with them
      const int32 N = G.Index(C % G.NX + Moves[M].X, C / G.NX + Moves[M].Y);
      FVector Blocked;
      if (N != INDEX_NONE && G.Walkable[N] &&
          (!UNavigationSystemV1::NavigationRaycast(&World, G.Points[C], G.Points[N], Blocked) || !UNavigationSystemV1::NavigationRaycast(&World, G.Points[N], G.Points[C], Blocked))) {
        G.Joined[C] |= 1 << M;
        G.Joined[N] |= 1 << (M + 1);
      }
    }
  }
  return G;
}

// The route's turns.
TArray<FVector> Turns(const TArray<FVector> &Path) {
  TArray<FVector> Out;
  for (int32 I = 0; I < Path.Num(); ++I) {
    const bool bTurn = I == 0 || I == Path.Num() - 1 || !(Path[I] - Path[I - 1]).GetSafeNormal2D().Equals((Path[I + 1] - Path[I]).GetSafeNormal2D(), 1e-3);
    if (bTurn && (Out.Num() == 0 || !Out.Last().Equals(Path[I], 0.1))) {
      Out.Add(Path[I]);
    }
  }
  return Out;
}
} // namespace

FRouteResult HiddenRoute(UWorld &World, const TArray<FGuard> &Guards, const FVector &Start, const FVector &Goal, const FPlayer &Player) {
  FRouteResult Out;
  FBox Area(ForceInit);
  Area += Start;
  Area += Goal;
  for (const FGuard &G : Guards) {
    Area += G.Base;
    for (const FVector &P : G.Spec.Route) {
      Area += P;
    }
  }
  Area = Area.ExpandBy(FVector(800.0, 800.0, 0.0));
  const FGrid Grid = Sample(World, Area, Player.Cell, (Start.Z + Goal.Z) * 0.5);
  Out.Cell = Grid.Cell;
  const int32 Cells = Grid.Points.Num();
  const double Dt = Grid.Cell / Player.SneakSpeed;
  Out.Layers = FMath::Clamp(FMath::CeilToInt(Player.Horizon / Dt), 1, MaxStates / FMath::Max(1, Cells));
  for (const bool bWalk : Grid.Walkable) {
    Out.Walkable += bWalk ? 1 : 0;
  }
  const int32 From = Grid.CellAt(Start), To = Grid.CellAt(Goal);
  if (From == INDEX_NONE || To == INDEX_NONE || !Grid.Walkable[From] || !Grid.Walkable[To]) {
    Out.Note = TEXT("the start or the goal is not on the nav mesh");
    return Out;
  }
  // The search's guards: the cone widened by 15 degrees and the far range by two cells.
  TArray<FGuard> Wide = Guards;
  for (FGuard &G : Wide) {
    G.Spec.Peripheral = FMath::Min(180.0, G.Spec.Peripheral + 15.0);
    G.Spec.Focus = FMath::Min(G.Spec.Focus, G.Spec.Peripheral);
    G.Spec.Far += 2.0 * Grid.Cell;
    G.Spec.PeripheralFactor = FMath::Max(G.Spec.PeripheralFactor, 0.01);
  }
  TArray<TArray<TPair<FVector, double>>> Poses; // per layer, per guard
  Poses.SetNum(Out.Layers + 1);
  TBitArray<> Known(false, Cells * (Out.Layers + 1)), Hidden(false, Cells * (Out.Layers + 1));
  const auto IsHidden = [&](int32 C, int32 K) {
    const int32 Key = K * Cells + C;
    if (!Known[Key]) {
      if (Poses[K].Num() == 0) {
        for (const FGuard &G : Wide) {
          TPair<FVector, double> &P = Poses[K].AddDefaulted_GetRef();
          Pose(G.Spec, K * Dt, G.Base, G.BaseYaw, P.Key, P.Value);
        }
      }
      bool bHidden = true;
      for (int32 G = 0; G < Wide.Num() && bHidden; ++G) {
        bHidden = SeenBy(World, Wide[G], Poses[K][G].Key, Poses[K][G].Value, Grid.Points[C] + FVector(0, 0, Player.CrouchHeight), Player.CrouchHeight, true) <= 0.0;
      }
      Known[Key] = true;
      Hidden[Key] = bHidden;
    }
    return static_cast<bool>(Hidden[Key]);
  };
  // Moving into C at layer K (its poses known): no guard hears the crouching step.
  TBitArray<> Listened(false, Cells * (Out.Layers + 1)), Quiet(false, Cells * (Out.Layers + 1));
  const auto IsQuiet = [&](int32 C, int32 K) {
    const int32 Key = K * Cells + C;
    if (!Listened[Key]) {
      bool bQuiet = true;
      for (int32 G = 0; G < Wide.Num() && bQuiet; ++G) {
        bQuiet = HeardBy(World, Wide[G], Poses[K][G].Key, Grid.Points[C] + FVector(0, 0, Player.CrouchHeight), Player.SneakSpeed, true) <= 0.0;
      }
      Listened[Key] = true;
      Quiet[Key] = bQuiet;
    }
    return static_cast<bool>(Quiet[Key]);
  };
  for (int32 C = 0; C < Cells; ++C) {
    for (int32 G = 0; G < Guards.Num() && Grid.Walkable[C]; ++G) {
      FVector At;
      double Yaw;
      Pose(Guards[G].Spec, 0.0, Guards[G].Base, Guards[G].BaseYaw, At, Yaw);
      if (SeenBy(World, Guards[G], At, Yaw, Grid.Points[C] + FVector(0, 0, Player.StandHeight), Player.StandHeight, false) > 0.0) {
        ++Out.SeenAtStart;
        break;
      }
    }
  }
  Out.bStartSeen = !IsHidden(From, 0);
  TArray<uint8> Came; // per state: 0 unreached, else the move that reached it plus one
  Came.Init(0, Cells * (Out.Layers + 1));
  TArray<int32> Now = {From}, Next;
  Came[From] = 1;
  int32 Arrived = INDEX_NONE;
  const double Ends = FPlatformTime::Seconds() + Player.BudgetSeconds;
  for (int32 K = 0; K < Out.Layers && !Out.bStartSeen && !Out.bTimedOut && Arrived == INDEX_NONE && Now.Num() > 0; ++K) {
    Next.Reset();
    for (int32 Each = 0; Each < Now.Num() && !Out.bTimedOut; ++Each) {
      const int32 C = Now[Each];
      Out.bTimedOut = (Each & 255) == 0 && FPlatformTime::Seconds() > Ends;
      for (int32 M = 0; M < 5; ++M) {
        const int32 N = M == 0 ? C : (Grid.Joined[C] & (1 << M)) ? Grid.Index(C % Grid.NX + Moves[M].X, C / Grid.NX + Moves[M].Y) : INDEX_NONE;
        if (N == INDEX_NONE || Came[(K + 1) * Cells + N] != 0 || !IsHidden(N, K + 1) || (M != 0 && !IsQuiet(N, K + 1))) {
          continue;
        }
        Came[(K + 1) * Cells + N] = static_cast<uint8>(M + 1);
        Next.Add(N);
        Arrived = N == To ? K + 1 : Arrived;
      }
    }
    Swap(Now, Next);
  }
  if (Arrived == INDEX_NONE) {
    Out.Note = Out.bTimedOut ? FString::Printf(TEXT("the search ran out of its %.1f s budget"), Player.BudgetSeconds) : Out.bStartSeen ? TEXT("a guard sees the start") : TEXT("no hidden route within the horizon");
    return Out;
  }
  TArray<FVector> Path; // one point per step
  for (int32 K = Arrived, C = To; K >= 0; --K) {
    Path.Insert(Grid.Points[C], 0);
    const int32 M = Came[K * Cells + C] - 1;
    C = K > 0 ? Grid.Index(C % Grid.NX - Moves[M].X, C / Grid.NX - Moves[M].Y) : C;
  }
  Out.bFound = true;
  Out.Seconds = Arrived * Dt;
  for (int32 I = 1; I < Path.Num(); ++I) {
    Out.Length += FVector::Dist2D(Path[I - 1], Path[I]);
  }
  Out.Points = Turns(Path);
  // The replay at the guards' own rate, through their exact sight.
  TArray<FSim> Sims;
  Sims.SetNum(Guards.Num());
  for (int32 G = 0; G < Guards.Num(); ++G) {
    Sims[G].Begin(Guards[G]);
  }
  for (int32 Tick = 1; Tick * StepSeconds <= Out.Seconds + 1e-9; ++Tick) {
    const double F = Tick * StepSeconds / Dt;
    const int32 I = FMath::Min(FMath::FloorToInt(F), Path.Num() - 1);
    const FVector &Ahead = Path[FMath::Min(I + 1, Path.Num() - 1)];
    const FVector At = FMath::Lerp(Path[I], Ahead, F - I);
    const double Speed = Path[I].Equals(Ahead, 0.1) ? 0.0 : Player.SneakSpeed; // a step stayed is silent
    for (int32 G = 0; G < Guards.Num(); ++G) {
      Sims[G].Tick(World, Guards[G], At + FVector(0, 0, Player.CrouchHeight), Player.CrouchHeight, true, Speed);
      Out.Peak = FMath::Max(Out.Peak, Sims[G].S.Alertness);
    }
  }
  return Out;
}
} // namespace McpStealth
