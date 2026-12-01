// Copyright (c) 2025 EngineWire Contributors
// The compiled companion held to the model: CompanionDecide after every step of scripted and seeded leaders (walking
// and standing in spells, so that idling, wandering, yielding, running and teleporting all come up), CompanionSlot at
// seeded leaders, and CompanionSeen of points about each site from cameras near it, against the cone and the level.
#include "Domains/AI/Companion/McpCompanionWorld.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "GameFramework/Actor.h"
#include "Math/RandomStream.h"

namespace McpCompanion {
namespace {
FVector Around(FRandomStream &Random, double Reach) { return FRotator(0, Random.FRandRange(-180.f, 180.f), 0).Vector() * Random.FRandRange(0.f, 1.f) * Reach; }

void JudgeDecide(AActor &Probe, const FSpec &Spec, FMcpRuleJudge &Judge, int32 &Runs, int32 &Steps) {
  FRandomStream Random(20261123);
  for (int32 Run = 0; Run < 10; ++Run) {
    FState S;
    WriteState(Probe, S);
    ++Runs;
    bool bSame = true;
    FInput In;
    In.LeaderAt = FVector(Random.FRandRange(-3000.f, 3000.f), Random.FRandRange(-3000.f, 3000.f), 100);
    In.Here = Slot(Spec, In.LeaderAt, 0);
    for (int32 K = 0; K < 300 && bSame; ++K) {
      // Run 0: the leader walks off at a jog, stands still long enough to idle, then is gone past the leash unseen.
      // The rest: spells of 40 steps walking or standing, the companion near, behind, ahead or far, seen or not.
      const bool bWalking = Run == 0 ? K < 60 || K >= 200 : (K / 40) % 2 == 0;
      In.LeaderSpeed = bWalking ? (Run == 0 ? 450.0 : Random.FRandRange(StillSpeed, 900.f)) : (Random.FRand() < 0.5f ? 0.0 : Random.FRandRange(0.f, StillSpeed * 0.9f));
      In.LeaderYaw = Run == 0 ? 0.0 : Random.FRandRange(-180.f, 180.f);
      In.LeaderAt += FRotator(0, In.LeaderYaw, 0).Vector() * In.LeaderSpeed * StepSeconds;
      const double Reach = Run == 0 ? (K < 200 ? Spec.RunAt * 0.5 : Spec.Leash * 1.5) : Random.FRandRange(0.f, 1.3f) * Spec.Leash;
      In.Here = Random.FRand() < 0.2f ? In.LeaderAt + FRotator(0, In.LeaderYaw, 0).Vector() * Random.FRandRange(0.f, 1.f) * (In.LeaderSpeed + Spec.Clearance)
                                      : In.LeaderAt + Around(Random, Reach);
      In.bSeenHere = Run == 0 ? false : Random.FRand() < 0.5f;
      In.bSeenSlot = Run == 0 ? false : Random.FRand() < 0.5f;
      In.Wander = In.LeaderAt + Around(Random, Spec.WanderRadius);
      bSame = CallDecide(Probe, In);
      Decide(Spec, In, S);
      ++Steps;
      FString Why = bSame ? FString() : TEXT("CompanionDecide did not run");
      bSame = bSame && Same(S, ReadState(Probe), Why);
      Judge(TEXT("conformance"), bSame, FString::Printf(TEXT("decide run %d, step %d (leader at %s, speed %.3f): %s"), Run, K + 1, *In.LeaderAt.ToString(), In.LeaderSpeed, *Why));
    }
  }
}
} // namespace

bool JudgeConformance(UWorld &World, AActor &Probe, const FSpec &Spec, const TArray<FVector> &Sites, FMcpRuleJudge &Judge, int32 &Runs, int32 &Steps, int32 &Checks) {
  JudgeDecide(Probe, Spec, Judge, Runs, Steps);
  FRandomStream Random(11);
  for (int32 K = 0; K < 24; ++K) {
    const FVector Leader(Random.FRandRange(-5000.f, 5000.f), Random.FRandRange(-5000.f, 5000.f), Random.FRandRange(-200.f, 200.f));
    const double Yaw = Random.FRandRange(-180.f, 180.f);
    FVector Real = FVector::ZeroVector;
    const bool bCalled = CallSlot(Probe, Leader, Yaw, Real);
    const FVector Model = Slot(Spec, Leader, Yaw);
    ++Checks;
    Judge(TEXT("conformance"), bCalled && Real.Equals(Model, 1e-6),
          FString::Printf(TEXT("the slot of a leader at %s facing %.3f is %s, the model %s"), *Leader.ToString(), Yaw, *Real.ToString(), *Model.ToString()));
  }
  for (const FVector &Site : Sites) {
    for (int32 K = 0; K < 32; ++K) {
      const FVector Eye = Site + Around(Random, 1500) + FVector(0, 0, Random.FRandRange(50.f, 400.f));
      const FVector Forward = FRotator(Random.FRandRange(-30.f, 30.f), Random.FRandRange(-180.f, 180.f), 0).Vector();
      // Half toward where the camera looks (in its cone or about it), half anywhere about the site.
      const FVector Point = K % 2 == 0 ? Eye + FRotator(0, Forward.Rotation().Yaw + Random.FRandRange(-1.2f, 1.2f) * Spec.ViewAngle * 0.5, 0).Vector() * Random.FRandRange(50.f, 3000.f)
                                       : Site + Around(Random, 1500) + FVector(0, 0, Random.FRandRange(0.f, 200.f));
      bool bSeen = false;
      const bool bCalled = CallSeen(Probe, Point, Eye, Forward, bSeen);
      const bool bModel = SeenInLevel(World, Spec, &Probe, Point, Eye, Forward);
      ++Checks;
      Judge(TEXT("conformance"), bCalled && bSeen == bModel,
            FString::Printf(TEXT("from %s looking %s it %s %s, the model %s"), *Eye.ToString(), *Forward.ToString(), bSeen ? TEXT("sees") : TEXT("does not see"), *Point.ToString(),
                            bModel ? TEXT("sees it") : TEXT("does not")));
    }
  }
  return true;
}
} // namespace McpCompanion
