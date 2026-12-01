// Copyright (c) 2025 EngineWire Contributors
// Guards in the level: their sight traced and lit, the model ticked with sight and hearing, the careless walk.
#include "Domains/AI/Stealth/McpStealthWorld.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace McpStealth {
double SeenBy(UWorld &World, const FGuard &Guard, const FVector &At, double Yaw, const FVector &Target, double HalfHeight, bool bCrouched, const AActor *Watched) {
  if (!InView(Guard.Spec, At, Yaw, Target)) {
    return 0.0;
  }
  FCollisionQueryParams Params(SCENE_QUERY_STAT(StealthSight), false);
  if (Guard.Actor) {
    Params.AddIgnoredActor(Guard.Actor);
  }
  const FVector Eye = At + FVector(0, 0, Guard.Spec.EyeHeight);
  const double Seen = Sight(Guard.Spec, At, Yaw, Target, bCrouched, !World.LineTraceTestByChannel(Eye, Target, ECC_Visibility, Params));
  return Seen > 0.0 && Guard.Spec.bLight ? Seen * LitFactor(Guard.Spec, BodyLux(World, Guard.Actor, Guard.Lights, Guard.Spec, Target, HalfHeight, Watched)) : Seen;
}

void FSim::Begin(const FGuard &Guard) {
  S = FState();
  Pose(Guard.Spec, 0.0, Guard.Base, Guard.BaseYaw, At, Yaw);
  LastKnown = FVector::ZeroVector;
  Peak = 0;
  Heard = 0;
}

void FSim::Tick(UWorld &World, const FGuard &Guard, const FVector &Target, double HalfHeight, bool bCrouched, double Speed) {
  if (S.State == EState::Unaware) {
    S.Time = S.Time + StepSeconds;
    Pose(Guard.Spec, S.Time, Guard.Base, Guard.BaseYaw, At, Yaw);
  } else {
    Yaw = Facing(At, LastKnown);
  }
  const double Seen = SeenBy(World, Guard, At, Yaw, Target, HalfHeight, bCrouched);
  LastKnown = Seen > 0.0 ? Target : LastKnown;
  double HeardFor = 0.0;
  Heard = Footfalls(Guard.Spec, Speed, S, HeardFor) > 0 ? HeardBy(World, Guard, At, Target, Speed, bCrouched) : 0.0;
  LastKnown = Seen <= 0.0 && Heard > 0.0 ? Target : LastKnown;
  Step(Guard.Spec, Seen, Heard, HeardFor, S);
  Peak = FMath::Max(Peak, S.Alertness);
}

FWalkResult CarelessWalk(UWorld &World, const TArray<FGuard> &Guards, const FVector &Start, const FVector &Goal, const FPlayer &Player) {
  FWalkResult Out;
  const UNavigationPath *Path = UNavigationSystemV1::FindPathToLocationSynchronously(&World, Start, Goal);
  if (!Path || !Path->IsValid() || Path->IsPartial() || Path->PathPoints.Num() < 2) {
    return Out;
  }
  Out.bPath = true;
  const TArray<FVector> &P = Path->PathPoints;
  TArray<FSim> Sims;
  Sims.SetNum(Guards.Num());
  for (int32 G = 0; G < Guards.Num(); ++G) {
    Sims[G].Begin(Guards[G]);
  }
  int32 Leg = 0;
  double Along = 0; // into the leg
  for (int32 Step = 1; Leg < P.Num() - 1 && Step < 100000; ++Step) {
    double Left = Player.WalkSpeed * StepSeconds;
    while (Leg < P.Num() - 1 && Along + Left >= FVector::Dist(P[Leg], P[Leg + 1])) {
      Left -= FVector::Dist(P[Leg], P[Leg + 1]) - Along;
      Along = 0;
      ++Leg;
    }
    Along += Leg < P.Num() - 1 ? Left : 0;
    const FVector At = Leg < P.Num() - 1 ? P[Leg] + (P[Leg + 1] - P[Leg]).GetSafeNormal() * Along : P.Last();
    Out.Seconds = Step * StepSeconds;
    for (int32 G = 0; G < Guards.Num(); ++G) {
      Sims[G].Tick(World, Guards[G], At + FVector(0, 0, Player.StandHeight), Player.StandHeight, false, Player.WalkSpeed);
      Out.Peak = FMath::Max(Out.Peak, Sims[G].S.Alertness);
      if (Out.HeardAt < 0 && Sims[G].Heard > 0.0) {
        Out.HeardAt = Out.Seconds;
      }
      if (Out.SuspectedAt < 0 && Sims[G].S.State != EState::Unaware) {
        Out.SuspectedAt = Out.Seconds;
      }
      if (!Out.bCaught && Sims[G].S.State == EState::Alerted) {
        Out.bCaught = true;
        Out.CaughtAt = Out.Seconds;
        Out.By = Guards[G].Name;
      }
    }
  }
  return Out;
}
} // namespace McpStealth
