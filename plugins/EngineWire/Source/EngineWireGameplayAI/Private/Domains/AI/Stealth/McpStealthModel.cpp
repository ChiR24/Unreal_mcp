// Copyright (c) 2025 EngineWire Contributors
// The guard's model: its patrol pose, its sight, its light and hearing curves and its alertness step, in the operations (and their order) of the
// compiled functions, so that the Blueprint and the model agree to rounding.
#include "Domains/AI/Stealth/McpStealth.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpStealth {
namespace {
double DegAtan2(double Y, double X) { return (180.0) / UE_DOUBLE_PI * FMath::Atan2(Y, X); }
double DegAcos(double A) { return (180.0) / UE_DOUBLE_PI * FMath::Acos(A); }
double Percent(double A, double B) { return B != 0.0 ? FMath::Fmod(A, B) : 0.0; }
} // namespace

double Facing(const FVector &At, const FVector &Point) { return DegAtan2(Point.Y - At.Y, Point.X - At.X); }

bool Pose(const FSpec &Spec, double T, const FVector &Base, double BaseYaw, FVector &OutAt, double &OutYaw) {
  const TArray<FVector> &R = Spec.Route;
  const int32 N = R.Num();
  if (N < 2) {
    OutAt = Base;
    OutYaw = Spec.ScanAngle > 0.0 && Spec.ScanPeriod > 0.0 ? BaseYaw + Spec.ScanAngle * FMath::Sin(UE_DOUBLE_TWO_PI * ((T + Spec.Phase) / Spec.ScanPeriod)) : BaseYaw;
    return false;
  }
  double Cycle = 0;
  for (int32 I = 0; I < N; ++I) {
    Cycle = Cycle + (Spec.Wait + FVector::Distance(R[I], R[(I + 1) % N]) / Spec.Speed);
  }
  const double Tau = Percent(T + Spec.Phase, Cycle);
  double Acc = 0;
  bool bFound = false;
  for (int32 I = 0; I < N; ++I) {
    const FVector &Next = R[(I + 1) % N];
    const double Dur = FVector::Distance(R[I], Next) / Spec.Speed;
    if (!bFound && (Tau < Acc + (Spec.Wait + Dur) || I == N - 1)) {
      bFound = true;
      const double Into = Tau - Acc;
      const double Seg = DegAtan2(Next.Y - R[I].Y, Next.X - R[I].X);
      if (Into < Spec.Wait) {
        OutAt = R[I];
        OutYaw = Seg + Spec.ScanAngle * FMath::Sin(UE_DOUBLE_TWO_PI * (Into / Spec.Wait));
      } else {
        OutAt = R[I] + (Next - R[I]) * FMath::Clamp((Into - Spec.Wait) / Dur, 0.0, 1.0);
        OutYaw = Seg;
      }
    }
    Acc = Acc + (Spec.Wait + Dur);
  }
  OutAt = OutAt + FVector(0, 0, Spec.GroundOffset);
  return true;
}

namespace {
// The sight before posture and the line: range times cone.
double Open(const FSpec &Spec, const FVector &At, double Yaw, const FVector &Target) {
  const FVector Eye = At + FVector(0, 0, Spec.EyeHeight);
  const double D = FVector::Distance(Eye, Target);
  const double Range = 1.0 - FMath::Clamp((D - Spec.Near) / (Spec.Far - Spec.Near), 0.0, 1.0);
  const FVector Forward = FRotator(0, Yaw, 0).Vector();
  const FVector Way = (Target - Eye).GetSafeNormal2D(1.e-4f);
  const double Angle = DegAcos(FMath::Clamp(FVector::DotProduct(Forward, Way), -1.0, 1.0));
  const double Cone = Angle <= Spec.Focus ? 1.0 : Angle <= Spec.Peripheral ? Spec.PeripheralFactor : 0.0;
  return Range * Cone;
}
} // namespace

bool InView(const FSpec &Spec, const FVector &At, double Yaw, const FVector &Target) { return Open(Spec, At, Yaw, Target) > 0.0; }

double Sight(const FSpec &Spec, const FVector &At, double Yaw, const FVector &Target, bool bCrouched, bool bClear) {
  double Seen = Open(Spec, At, Yaw, Target);
  Seen = bCrouched ? Seen * Spec.CrouchFactor : Seen;
  return Seen > 0.0 && bClear ? Seen : 0.0;
}

int32 Footfalls(const FSpec &Spec, double Speed, FState &S, double &OutFor) {
  OutFor = 0.0;
  if (!(Speed > Spec.QuietSpeed)) {
    return 0;
  }
  S.Walked = S.Walked + Speed * StepSeconds;
  const int32 Falls = FMath::FloorToInt(S.Walked / Spec.Stride);
  S.Walked = S.Walked - Falls * Spec.Stride;
  OutFor = Falls * Spec.Stride / Speed;
  return Falls;
}

void Step(const FSpec &Spec, double Seen, double Heard, double HeardFor, FState &S) {
  const EState Before = S.State;
  if (Seen > 0.0 || Heard > 0.0) {
    if (Seen > 0.0) {
      S.Alertness = FMath::Min(Spec.AlertAt, S.Alertness + Spec.Gain * Seen * StepSeconds);
    }
    if (Heard > 0.0 && S.Alertness < Spec.HearCap) {
      S.Alertness = FMath::Min(Spec.HearCap, S.Alertness + Spec.HearGain * Heard * HeardFor);
    }
    S.Unseen = 0;
  } else {
    S.Unseen = FMath::Min(S.Unseen + 1, 100000);
    if (S.Unseen > Spec.ForgetSteps()) {
      S.Alertness = FMath::Max(0.0, S.Alertness - Spec.Decay * StepSeconds);
    }
  }
  if (S.Alertness >= Spec.AlertAt) {
    S.State = EState::Alerted;
  } else if (S.State == EState::Alerted || S.State == EState::Searching) {
    S.State = S.State == EState::Alerted && S.Alertness > Spec.CalmAt ? EState::Alerted : S.Alertness <= 0.0 ? EState::Unaware : EState::Searching;
  } else {
    S.State = S.Alertness >= Spec.SuspiciousAt ? EState::Suspicious : EState::Unaware;
  }
  S.bChanged = S.State != Before;
}

double Log10(double A) { return FMath::Loge(A) / FMath::Loge(10.0); }

double LitFactor(const FSpec &Spec, double Lux) {
  const double Over = FMath::Clamp(FMath::Loge(FMath::Max(Lux, 1e-9) / Spec.DarkLux) / FMath::Loge(Spec.LitLux / Spec.DarkLux), 0.0, 1.0);
  return Spec.bLight ? Spec.DarkFactor + (1.0 - Spec.DarkFactor) * Over : 1.0;
}

FVector BodyPoint(const FSpec &Spec, const FVector &Centre, double HalfHeight, int32 K) {
  const double Share = 2.0 * (static_cast<double>(K) / static_cast<double>(FMath::Max(Spec.LightSamples - 1, 1))) - 1.0;
  return Centre + FVector(0.0, 0.0, Spec.LightSamples > 1 ? HalfHeight * Spec.BodySpan * Share : 0.0);
}

double StepLevel(const FSpec &Spec, double Speed, bool bCrouched, double SurfaceDb) {
  const double Level = Spec.StepDb + 20.0 * Log10(FMath::Max(Speed, Spec.QuietSpeed) / Spec.StepSpeed) + (bCrouched ? Spec.CrouchDb : 0.0) + SurfaceDb;
  return Speed <= Spec.QuietSpeed ? Silent : Level;
}

double Hearing(const FSpec &Spec, double Db) { return FMath::Clamp((Db - Spec.HearAt) / Spec.HearSpan, 0.0, 1.0); }

bool Same(const FState &Model, const FState &Real, FString &OutWhy) {
  const auto Off = [&](const TCHAR *What, double A, double B) {
    if (FMath::Abs(A - B) <= 1e-6 * FMath::Max(1.0, FMath::Abs(A))) {
      return false;
    }
    OutWhy = FString::Printf(TEXT("%s is %.9g, the model %.9g"), What, B, A);
    return true;
  };
  return !(Off(TEXT("alertness"), Model.Alertness, Real.Alertness) || Off(TEXT("unseen steps"), Model.Unseen, Real.Unseen) ||
           Off(TEXT("state"), static_cast<int32>(Model.State), static_cast<int32>(Real.State)) || Off(TEXT("changed"), Model.bChanged, Real.bChanged) ||
           Off(TEXT("patrol time"), Model.Time, Real.Time));
}
} // namespace McpStealth
