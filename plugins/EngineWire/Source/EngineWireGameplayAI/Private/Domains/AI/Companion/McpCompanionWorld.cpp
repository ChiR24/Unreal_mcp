// Copyright (c) 2025 EngineWire Contributors
// The companion in the level: the camera's sight traced, and the follow played over the nav mesh.
#include "Domains/AI/Companion/McpCompanionWorld.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "Math/RandomStream.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace McpCompanion {
namespace {
// A walker along a nav path.
struct FMover {
  TArray<FVector> P;
  int32 Leg = 0;
  double Along = 0;
  bool Set(UWorld &World, const FVector &From, const FVector &To) {
    const UNavigationPath *Path = UNavigationSystemV1::FindPathToLocationSynchronously(&World, From, To);
    Leg = 0;
    Along = 0;
    P = Path && Path->IsValid() && Path->PathPoints.Num() >= 2 ? Path->PathPoints : TArray<FVector>{From};
    return P.Num() >= 2;
  }
  bool Done() const { return Leg >= P.Num() - 1; }
  FVector Go(double Dist) {
    while (!Done() && Along + Dist >= FVector::Dist(P[Leg], P[Leg + 1])) {
      Dist -= FVector::Dist(P[Leg], P[Leg + 1]) - Along;
      Along = 0;
      ++Leg;
    }
    Along += Done() ? 0 : Dist;
    return Done() ? P.Last() : P[Leg] + (P[Leg + 1] - P[Leg]).GetSafeNormal() * Along;
  }
};

bool OnNav(UWorld &World, const FVector &Point, double Down, FVector &Out) {
  UNavigationSystemV1 *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
  FNavLocation Found;
  if (!Nav || !Nav->ProjectPointToNavigation(Point - FVector(0, 0, Down), Found, FVector(200, 200, 400))) {
    return false;
  }
  Out = Found.Location;
  return true;
}
// The leader's next stop: a nav mesh point within Radius of From that a whole path reaches, drawn from the request's
// seeded stream (uniform over the circle's area). GetRandomReachablePointInRadius draws from the engine's global
// FMath::FRand, so seed fixed nothing: the same request walked other legs run to run, and the short-leash proof
// teleported 5 times in one run and never in another, its legs too short for the companion to fall past the leash.
bool NextStop(UWorld &World, FRandomStream &Random, const FVector &From, double Radius, FMover &Walk, FVector &Out) {
  for (int32 Try = 0; Try < 32; ++Try) {
    const double Yaw = Random.FRandRange(-180.f, 180.f);
    const FVector Pick = From + FRotator(0, Yaw, 0).Vector() * Radius * FMath::Sqrt(Random.FRand());
    // The projection can move the point past Radius (onto a nearer arm of the mesh): the stop is drawn again. A partial
    // path ends short of the point, or on the floor below it: that point is not reachable from here.
    if (OnNav(World, Pick, 0, Out) && FVector::Dist2D(From, Out) <= Radius && Walk.Set(World, From, Out) &&
        FVector::Dist(Walk.P.Last(), Out) < 10.0) {
      return true;
    }
  }
  return false;
}
} // namespace

bool SeenInLevel(UWorld &World, const FSpec &Spec, const AActor *Ignore, const FVector &Point, const FVector &Eye, const FVector &Forward) {
  if (!InCone(Spec, Point, Eye, Forward)) {
    return false;
  }
  FCollisionQueryParams Params(SCENE_QUERY_STAT(CompanionSight), false);
  if (Ignore) {
    Params.AddIgnoredActor(Ignore);
  }
  return !World.LineTraceTestByChannel(Eye, Point, ECC_Visibility, Params);
}

FFollowResult Follow(UWorld &World, const FSpec &Spec, const FVector &Start, const FLeader &Leader) {
  FFollowResult Out;
  FVector Ground;
  if (!OnNav(World, Start, 0, Ground)) {
    Out.Note = TEXT("the start is not on a nav mesh (place a NavMeshBoundsVolume)");
    return Out;
  }
  FRandomStream Random(Leader.Seed);
  FVector L = Ground + FVector(0, 0, Leader.HalfHeight), C;
  double Yaw = 0;
  if (!OnNav(World, Slot(Spec, L, Yaw), Spec.HalfHeight, C)) {
    C = Ground;
  }
  C += FVector(0, 0, Spec.HalfHeight);
  FState S;
  FMover Walk, Me;
  FVector LastGoal = C;
  const int32 PauseSteps = FMath::CeilToInt32((Spec.IdleAfter + Spec.WanderSeconds + 1.0) / StepSeconds);
  int32 Block = 0;
  for (int32 Stop = 0; Stop < Leader.Stops; ++Stop) {
    FVector Next;
    if (!NextStop(World, Random, L - FVector(0, 0, Leader.HalfHeight), Leader.Radius, Walk, Next)) {
      continue;
    }
    Out.Route.Add(Next);
    ++Out.Stops;
    int32 Paused = -1, SettledAt = -1;
    for (int32 K = 0; K < 20000 && Paused < PauseSteps; ++K) {
      const FVector Was = L;
      if (!Walk.Done()) {
        L = Walk.Go(Leader.Speed * StepSeconds) + FVector(0, 0, Leader.HalfHeight);
      } else {
        ++Paused;
      }
      const FVector Moved = L - Was;
      Yaw = Moved.Size2D() > 0.01 ? FMath::RadiansToDegrees(FMath::Atan2(Moved.Y, Moved.X)) : Yaw;
      const FVector Look = FRotator(0, Yaw, 0).Vector();
      const FVector Eye = L + FVector(0, 0, Leader.EyeHeight);
      FInput In;
      In.Here = C;
      In.LeaderAt = L;
      In.LeaderYaw = Yaw;
      In.LeaderSpeed = Moved.Size() / StepSeconds;
      In.bSeenHere = SeenInLevel(World, Spec, nullptr, C, Eye, Look);
      In.bSeenSlot = SeenInLevel(World, Spec, nullptr, Slot(Spec, L, Yaw), Eye, Look);
      const FVector Roam = L + FRotator(0, Random.FRandRange(-180.f, 180.f), 0).Vector() * Random.FRandRange(0.f, 1.f) * Spec.WanderRadius;
      FVector Spot;
      In.Wander = OnNav(World, Roam, Leader.HalfHeight, Spot) ? Spot + FVector(0, 0, Spec.HalfHeight) : L;
      Decide(Spec, In, S);
      Out.Yields += S.bChanged && S.Mode == static_cast<int32>(EMode::Yield) ? 1 : 0;
      Out.Wanders += S.bChanged && S.Mode == static_cast<int32>(EMode::Wander) ? 1 : 0;
      if (S.bTeleported) {
        ++Out.Teleports;
        FVector Landed = S.Goal - FVector(0, 0, Spec.HalfHeight);
        Out.OffNav += OnNav(World, S.Goal, Spec.HalfHeight, Landed) ? 0 : 1;
        C = Landed + FVector(0, 0, Spec.HalfHeight);
        Me = FMover();
        LastGoal = S.Goal;
      } else if (S.Mode == static_cast<int32>(EMode::Settled)) {
        Me = S.bChanged ? FMover() : Me;
      } else {
        if (S.bChanged || FVector::Dist(S.Goal, LastGoal) > Spec.Repath) {
          Me.Set(World, C - FVector(0, 0, Spec.HalfHeight), S.Goal - FVector(0, 0, Spec.HalfHeight));
          LastGoal = S.Goal;
        }
        C = Me.P.Num() >= 2 ? Me.Go(S.Speed * StepSeconds) + FVector(0, 0, Spec.HalfHeight) : C;
      }
      Out.Seconds += StepSeconds;
      if (Paused < 0) {
        Out.MaxLag = FMath::Max(Out.MaxLag, (C - Slot(Spec, L, Yaw)).Size2D());
        const FVector Ahead = L + Look * Leader.Speed * 0.5;
        Block = (C - Ahead).Size2D() < Spec.Clearance * 0.5 ? Block + 1 : 0;
        Out.LongestBlock = FMath::Max(Out.LongestBlock, Block);
      } else if (SettledAt < 0 && (S.Mode == static_cast<int32>(EMode::Settled) || S.Mode == static_cast<int32>(EMode::Wander))) {
        SettledAt = Paused;
      }
    }
    const double Took = SettledAt < 0 ? PauseSteps * StepSeconds : SettledAt * StepSeconds;
    Out.WorstSettle = FMath::Max(Out.WorstSettle, Took);
    Out.Settled += SettledAt >= 0 && Took <= Leader.SettleSeconds ? 1 : 0;
  }
  Out.bRan = Out.Stops > 0;
  Out.Note = Out.bRan ? FString() : TEXT("the nav mesh around the start offers the leader nowhere to walk");
  return Out;
}
} // namespace McpCompanion
