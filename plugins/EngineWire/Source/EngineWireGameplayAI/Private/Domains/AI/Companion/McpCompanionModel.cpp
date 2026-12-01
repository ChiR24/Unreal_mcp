// Copyright (c) 2025 EngineWire Contributors
// The companion's model: its slot, its decision and its camera cone, in the operations (and their order) of the
// compiled functions, so that the Blueprint and the model agree to rounding.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpCompanion {
namespace {
double DegSin(double A) { return FMath::Sin(UE_DOUBLE_PI / (180.0) * A); }
double DegCos(double A) { return FMath::Cos(UE_DOUBLE_PI / (180.0) * A); }
double DegAcos(double A) { return (180.0) / UE_DOUBLE_PI * FMath::Acos(A); }
FVector Ahead(double Yaw) { return FVector(DegCos(Yaw), DegSin(Yaw), 0.0); }
FVector Beside(double Yaw) { return FVector(0.0 - DegSin(Yaw), DegCos(Yaw), 0.0); }
} // namespace

FVector Slot(const FSpec &Spec, const FVector &LeaderAt, double Yaw) { return LeaderAt + (Ahead(Yaw) * Spec.Forward + Beside(Yaw) * Spec.Right); }

void Decide(const FSpec &Spec, const FInput &In, FState &S) {
  S.bTeleported = false;
  const int32 Was = S.Mode;
  S.Still = In.LeaderSpeed < StillSpeed ? S.Still + StepSeconds : 0.0;
  const FVector At = Slot(Spec, In.LeaderAt, In.LeaderYaw);
  const FVector Rel = In.Here - In.LeaderAt;
  const double Front = FVector::DotProduct(Rel, Ahead(In.LeaderYaw));
  const double Side = FVector::DotProduct(Rel, Beside(In.LeaderYaw));
  if (Rel.Size2D() > Spec.Leash && !In.bSeenHere && !In.bSeenSlot) {
    S.Mode = static_cast<int32>(EMode::Teleport);
    S.Goal = At;
    S.bTeleported = true;
    S.WanderClock = 0.0;
    S.Speed = Spec.Run;
  } else if (In.LeaderSpeed >= StillSpeed && Front > 0.0 && Front < In.LeaderSpeed + Spec.Clearance && FMath::Abs(Side) < Spec.Clearance) {
    S.Mode = static_cast<int32>(EMode::Yield);
    S.Goal = In.Here + Beside(In.LeaderYaw) * (Side >= 0.0 ? Spec.Clearance * 2.0 : 0.0 - Spec.Clearance * 2.0);
    S.WanderClock = 0.0;
    S.Speed = Spec.Run;
  } else if (S.Still >= Spec.IdleAfter && Spec.WanderRadius > 0.0 && (In.Here - At).Size2D() <= Spec.RunAt) {
    S.Mode = static_cast<int32>(EMode::Wander);
    S.WanderClock = S.WanderClock - StepSeconds;
    if (S.WanderClock <= 0.0) {
      S.Goal = In.Wander;
      S.WanderClock = Spec.WanderSeconds;
    }
    S.Speed = Spec.Walk;
  } else {
    S.WanderClock = 0.0;
    S.Goal = At;
    const double D = (In.Here - At).Size2D();
    // Settled holds until the slot is twice the arrive distance away, so it does not stutter at the edge.
    const double Hold = Was == static_cast<int32>(EMode::Settled) ? Spec.Arrive * 2.0 : Spec.Arrive;
    S.Mode = D <= Hold ? 0 : D > Spec.RunAt ? 2 : 1;
    S.Speed = S.Mode == 2 ? Spec.Run : Spec.Walk;
  }
  S.bChanged = S.Mode != Was;
}

bool InCone(const FSpec &Spec, const FVector &Point, const FVector &Eye, const FVector &Forward) {
  const FVector Way = (Point - Eye).GetSafeNormal(0.0001f);
  const double Angle = DegAcos(FMath::Clamp(FVector::DotProduct(Forward, Way), -1.0, 1.0));
  return Angle <= Spec.ViewAngle * 0.5 && FVector::Distance(Eye, Point) <= Spec.SightRange;
}

bool Same(const FState &M, const FState &R, FString &OutWhy) {
  const TPair<bool, FString> Checks[] = {
      {M.Mode == R.Mode && M.bChanged == R.bChanged && M.bTeleported == R.bTeleported,
       FString::Printf(TEXT("mode %d (changed %d, teleported %d), the model %d (%d, %d)"), R.Mode, R.bChanged, R.bTeleported, M.Mode, M.bChanged, M.bTeleported)},
      {FMath::Abs(M.Still - R.Still) < 1e-9 && FMath::Abs(M.WanderClock - R.WanderClock) < 1e-9,
       FString::Printf(TEXT("still %.6f wander clock %.6f, the model %.6f %.6f"), R.Still, R.WanderClock, M.Still, M.WanderClock)},
      {FMath::Abs(M.Speed - R.Speed) < 1e-9 && M.Goal.Equals(R.Goal, 1e-6),
       FString::Printf(TEXT("goal %s at %.3f, the model %s at %.3f"), *R.Goal.ToString(), R.Speed, *M.Goal.ToString(), M.Speed)},
  };
  for (const TPair<bool, FString> &Check : Checks) {
    if (!Check.Key) {
      OutWhy = Check.Value;
      return false;
    }
  }
  return true;
}
} // namespace McpCompanion
