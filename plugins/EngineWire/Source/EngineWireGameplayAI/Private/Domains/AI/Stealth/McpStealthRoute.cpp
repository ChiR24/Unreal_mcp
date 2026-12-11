// Copyright (c) 2025 EngineWire Contributors
// The hidden route: the nav mesh sampled on a grid of cells, each cell holding a node for every walkable surface over
// it (a floor, the storey above, a roof), and a breadth-first search over (node, time step) in which each step a
// crouching player stays or moves to a node of a neighbouring cell joined to it on the nav mesh, every state is out of
// every guard's sight at its time (the light it is in counted), and no guard hears a step it moves. The guards' cones
// are widened by a margin for the search, so that the route keeps clear of their edges between steps; the first route
// to reach the goal is the earliest. It is then replayed at 10 Hz through each guard's exact model, which says whether
// the guards stayed unaware.
#include "Domains/AI/Stealth/McpStealthWorld.h"
#include "Domains/Navigation/McpNavProbe.h"

#include "HAL/PlatformTime.h"

#include "Engine/World.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace McpStealth {
namespace {
constexpr int32 MaxCells = 40000, MaxStates = 4000000;

struct FGrid {
  FVector Min;
  double Cell = 50, Climb = 0, Height = 0;
  int32 NX = 0, NY = 0;
  TArray<TArray<int32>> Surfaces; // per cell: its nodes, one per walkable surface over it
  TArray<FVector> Points;         // per node: the surface's point nearest the cell's centre
  TArray<int32> CellOf;           // per node
  TArray<TArray<int32>> Links;    // per node: the nodes of neighbouring cells it is joined to
  int32 Index(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < NX && Y < NY ? Y * NX + X : INDEX_NONE; }
  // The node P stands on: of P's cell's surfaces, the one P is on or over by no more than the agent's height.
  int32 NodeAt(const FVector &P) const {
    const int32 C = Index(FMath::FloorToInt((P.X - Min.X) / Cell), FMath::FloorToInt((P.Y - Min.Y) / Cell));
    int32 Best = INDEX_NONE;
    for (int32 Each = 0; C != INDEX_NONE && Each < Surfaces[C].Num(); ++Each) {
      const int32 N = Surfaces[C][Each];
      const double Over = P.Z - Points[N].Z;
      if (Over >= -Climb && Over <= Height && (Best == INDEX_NONE || FMath::Abs(Over) < FMath::Abs(P.Z - Points[Best].Z))) {
        Best = N;
      }
    }
    return Best;
  }
};

FGrid Sample(UWorld &World, const FBox &Area, double Cell) {
  FGrid G;
  const FVector Size = Area.GetSize();
  G.Cell = FMath::Max(Cell, FMath::Sqrt(Size.X * Size.Y / MaxCells) + 1.0);
  G.Min = Area.Min;
  G.NX = FMath::Max(1, FMath::CeilToInt(Size.X / G.Cell));
  G.NY = FMath::Max(1, FMath::CeilToInt(Size.Y / G.Cell));
  G.Surfaces.SetNum(G.NX * G.NY);
  UNavigationSystemV1 *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
  const ARecastNavMesh *Mesh = Nav ? Cast<ARecastNavMesh>(Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
  if (!Mesh) {
    return G;
  }
  // One surface is what the agent walks on unbroken: within its step and what its steepest slope climbs in a cell.
  const McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(&World);
  G.Climb = Agent.StepHeight + G.Cell * FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Agent.MaxSlopeDeg, 0.0, 89.0)));
  G.Height = Agent.Height;
  // Every polygon over a cell gives its point nearest the cell's centre (on the polygon's surface where the centre is
  // over it); points within a climb of each other are one surface, kept at the point nearest the centre. Projecting the
  // centre alone would keep one surface, and the nav mesh's projection takes the polygon the centre is over: beside a
  // doorway that is the roof above, not the floor through the door.
  const double H = G.Cell * 0.5;
  TArray<FNavPoly> Polys;
  for (int32 C = 0; C < G.Surfaces.Num(); ++C) {
    const FVector2D Centre(G.Min.X + (C % G.NX + 0.5) * G.Cell, G.Min.Y + (C / G.NX + 0.5) * G.Cell);
    Polys.Reset();
    Mesh->GetPolysInBox(FBox(FVector(Centre - FVector2D(H, H), Area.Min.Z - 400.0), FVector(Centre + FVector2D(H, H), Area.Max.Z + 400.0)), Polys);
    for (const FNavPoly &Poly : Polys) {
      FVector On;
      if (!Mesh->GetClosestPointOnPoly(Poly.Ref, FVector(Centre, Poly.Center.Z), On) || FMath::Abs(On.X - Centre.X) > H || FMath::Abs(On.Y - Centre.Y) > H) {
        continue;
      }
      int32 *Same = G.Surfaces[C].FindByPredicate([&](int32 N) { return FMath::Abs(G.Points[N].Z - On.Z) <= G.Climb; });
      if (!Same) {
        G.Surfaces[C].Add(G.Points.Add(On));
        G.CellOf.Add(C);
      } else if (FVector2D::DistSquared(FVector2D(On), Centre) < FVector2D::DistSquared(FVector2D(G.Points[*Same]), Centre)) {
        G.Points[*Same] = On;
      }
    }
  }
  G.Links.SetNum(G.Points.Num());
  // Two nodes of neighbouring cells are joined where they are on one surface and the nav mesh runs between them
  // unbroken. A raycast along a polygon's side reads as blocked (a point on the edge of a passage a door leaves, no
  // wider than a cell), so where it does the nav mesh's own path says whether the step is one: no longer than a cell
  // and a half (round a corner).
  for (int32 C = 0; C < G.Surfaces.Num(); ++C) {
    for (const FIntPoint Step : {FIntPoint(1, 0), FIntPoint(0, 1)}) { // the reverse joins are set with them
      const int32 Beside = G.Index(C % G.NX + Step.X, C / G.NX + Step.Y);
      for (int32 Each = 0; Beside != INDEX_NONE && Each < G.Surfaces[C].Num(); ++Each) {
        const int32 A = G.Surfaces[C][Each];
        for (const int32 B : G.Surfaces[Beside]) {
          FVector Blocked;
          if (FMath::Abs(G.Points[A].Z - G.Points[B].Z) > G.Climb) {
            continue;
          }
          bool bJoined = !UNavigationSystemV1::NavigationRaycast(&World, G.Points[A], G.Points[B], Blocked) || !UNavigationSystemV1::NavigationRaycast(&World, G.Points[B], G.Points[A], Blocked);
          if (!bJoined) {
            const UNavigationPath *Path = UNavigationSystemV1::FindPathToLocationSynchronously(&World, G.Points[A], G.Points[B]);
            bJoined = Path && Path->IsValid() && !Path->IsPartial() && Path->GetPathLength() <= 1.5 * G.Cell;
          }
          if (bJoined) {
            G.Links[A].Add(B);
            G.Links[B].Add(A);
          }
        }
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
  const FGrid Grid = Sample(World, Area, Player.Cell);
  Out.Cell = Grid.Cell;
  const int32 Nodes = Grid.Points.Num();
  const double Dt = Grid.Cell / Player.SneakSpeed;
  // mcp-cap: reported horizonSeconds (the search's states are bounded; the horizon it covered is reported, and a route
  // not found within a cut horizon is no proof there is none)
  const int32 Wanted = FMath::Max(1, FMath::CeilToInt(Player.Horizon / Dt));
  Out.Layers = FMath::Min(Wanted, FMath::Max(1, MaxStates / FMath::Max(1, Nodes)));
  Out.bHorizonCut = Out.Layers < Wanted;
  Out.HorizonSeconds = Out.Layers * Dt;
  for (const TArray<int32> &Here : Grid.Surfaces) {
    Out.Walkable += Here.Num() > 0 ? 1 : 0;
  }
  const int32 From = Grid.NodeAt(Start), To = Grid.NodeAt(Goal);
  if (From == INDEX_NONE || To == INDEX_NONE) {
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
  TBitArray<> Known(false, Nodes * (Out.Layers + 1)), Hidden(false, Nodes * (Out.Layers + 1));
  const auto IsHidden = [&](int32 C, int32 K) {
    const int32 Key = K * Nodes + C;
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
  TBitArray<> Listened(false, Nodes * (Out.Layers + 1)), Quiet(false, Nodes * (Out.Layers + 1));
  const auto IsQuiet = [&](int32 C, int32 K) {
    const int32 Key = K * Nodes + C;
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
  TBitArray<> Counted(false, Grid.Surfaces.Num()); // the cells seen standing at the start, on any of their surfaces
  for (int32 C = 0; C < Nodes; ++C) {
    for (int32 G = 0; G < Guards.Num() && !Counted[Grid.CellOf[C]]; ++G) {
      FVector At;
      double Yaw;
      Pose(Guards[G].Spec, 0.0, Guards[G].Base, Guards[G].BaseYaw, At, Yaw);
      if (SeenBy(World, Guards[G], At, Yaw, Grid.Points[C] + FVector(0, 0, Player.StandHeight), Player.StandHeight, false) > 0.0) {
        ++Out.SeenAtStart;
        Counted[Grid.CellOf[C]] = true;
      }
    }
  }
  Out.bStartSeen = !IsHidden(From, 0);
  TArray<int32> Came; // per state: 0 unreached, else the node it was reached from plus one
  Came.Init(0, Nodes * (Out.Layers + 1));
  TArray<int32> Now = {From}, Next;
  TBitArray<> Ever(false, Nodes); // nodes reached at any step
  Ever[From] = true;
  Came[From] = From + 1;
  int32 Arrived = INDEX_NONE;
  const double Ends = FPlatformTime::Seconds() + Player.BudgetSeconds;
  for (int32 K = 0; K < Out.Layers && !Out.bStartSeen && !Out.bTimedOut && Arrived == INDEX_NONE && Now.Num() > 0; ++K) {
    Next.Reset();
    for (int32 Each = 0; Each < Now.Num() && !Out.bTimedOut; ++Each) {
      const int32 C = Now[Each];
      Out.bTimedOut = (Each & 255) == 0 && FPlatformTime::Seconds() > Ends;
      for (int32 M = -1; M < Grid.Links[C].Num(); ++M) { // stay, or step to a joined node
        const int32 N = M < 0 ? C : Grid.Links[C][M];
        if (Came[(K + 1) * Nodes + N] != 0 || !IsHidden(N, K + 1) || (M >= 0 && !IsQuiet(N, K + 1))) {
          continue;
        }
        Came[(K + 1) * Nodes + N] = C + 1;
        Ever[N] = true;
        Next.Add(N);
        Arrived = N == To ? K + 1 : Arrived;
      }
    }
    Swap(Now, Next);
  }
  if (Arrived == INDEX_NONE) {
    // How far a hidden walk got: the cells it reached, and the one nearest the goal (where the way on is shut).
    TBitArray<> Walked(false, Grid.Surfaces.Num());
    for (TConstSetBitIterator<> It(Ever); It; ++It) {
      Out.Reached += Walked[Grid.CellOf[It.GetIndex()]] ? 0 : 1;
      Walked[Grid.CellOf[It.GetIndex()]] = true;
      const double Cm = FVector::Dist(Grid.Points[It.GetIndex()], Goal);
      if (Out.ClosestCm < 0 || Cm < Out.ClosestCm) {
        Out.ClosestCm = Cm;
        Out.Closest = Grid.Points[It.GetIndex()];
      }
    }
    Out.Note = Out.bTimedOut     ? FString::Printf(TEXT("the search ran out of its %.1f s budget"), Player.BudgetSeconds)
               : Out.bStartSeen  ? FString(TEXT("a guard sees the start"))
               : Out.bHorizonCut ? FString::Printf(TEXT("no hidden route within the %.1f s searched, short of the %.1f s horizon (the area holds too many cells for more): give a larger cell"), Out.HorizonSeconds, Player.Horizon)
                                 : FString(TEXT("no hidden route within the horizon"));
    return Out;
  }
  TArray<FVector> Path; // one point per step
  for (int32 K = Arrived, C = To; K >= 0; --K) {
    Path.Insert(Grid.Points[C], 0);
    C = Came[K * Nodes + C] - 1;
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
