// Copyright (c) 2025 EngineWire Contributors
// The weapon's model: one 60 Hz frame of fire, reload, recoil and spread; the round's flight as Projectile Movement
// steps it, the zeroing pitch, damage falloff and time to kill.
#include "Domains/Combat/Weapon/McpWeapon.h"

namespace McpWeapon {
FState Initial(const FSpec &Spec) {
  FState S;
  S.Ammo = Spec.Magazine;
  S.Spread = Spec.SpreadBase;
  return S;
}

bool Step(const FSpec &Spec, const FInput &In, FState &S) {
  const bool bPress = In.bFire && !S.bHeld;
  S.bHeld = In.bFire;
  S.Since = FMath::Min(S.Since + 1, 100000);
  if (S.Cooldown > 0) {
    S.Cooldown -= 1.0;
  }
  bool bFired = false;
  if (S.Reload > 0) {
    S.Reload -= 1;
    if (S.Reload == 0) {
      S.Ammo = Spec.Magazine;
      S.Shot = 0;
    }
  } else if (In.bReload && S.Ammo < Spec.Magazine) {
    S.Reload = Spec.ReloadFrames;
    S.Burst = 0;
  } else {
    if (Spec.Mode == EMode::Burst && bPress && S.Burst == 0) {
      S.Burst = Spec.Burst;
    }
    const bool bWant = Spec.Mode == EMode::Auto ? In.bFire : Spec.Mode == EMode::Semi ? bPress : S.Burst > 0;
    if (bWant && S.Cooldown <= 0 && S.Ammo > 0) {
      bFired = true;
      S.Ammo -= 1;
      S.Cooldown += Spec.FramesPerShot();
      S.Shots += 1;
      const int32 Kick = S.Shot % FMath::Max(1, Spec.KickPitch.Num());
      S.RecoilPitch += Spec.KickPitch.IsValidIndex(Kick) ? Spec.KickPitch[Kick] : 0.0;
      S.RecoilYaw += Spec.KickYaw.IsValidIndex(Kick) ? Spec.KickYaw[Kick] : 0.0;
      S.Spread = FMath::Min(Spec.SpreadMax, S.Spread + Spec.SpreadPerShot);
      S.Shot += 1;
      S.Since = 0;
      if (Spec.Mode == EMode::Burst) {
        S.Burst -= 1;
      }
      if (S.Ammo == 0) {
        S.Reload = Spec.ReloadFrames;
        S.Burst = 0;
      }
    }
  }
  if (!bFired && S.Cooldown < 0) {
    S.Cooldown = 0;
  }
  // The view settles back and the spread closes once the delay after a shot has passed.
  if (S.Since > Spec.RecoverDelay) {
    const double Settle = Spec.Recover * StepSeconds;
    S.RecoilPitch -= FMath::Clamp(S.RecoilPitch, -Settle, Settle);
    S.RecoilYaw -= FMath::Clamp(S.RecoilYaw, -Settle, Settle);
    S.Spread = FMath::Max(Spec.SpreadBase, S.Spread - Spec.SpreadDecay * StepSeconds);
  }
  return bFired;
}

bool Same(const FState &Model, const FState &Real, FString &OutWhy) {
  struct FField {
    const TCHAR *Name;
    double Model, Real;
  };
  const FField Fields[] = {{TEXT("cooldown"), Model.Cooldown, Real.Cooldown},       {TEXT("spread"), Model.Spread, Real.Spread},
                           {TEXT("recoil pitch"), Model.RecoilPitch, Real.RecoilPitch}, {TEXT("recoil yaw"), Model.RecoilYaw, Real.RecoilYaw},
                           {TEXT("ammo"), double(Model.Ammo), double(Real.Ammo)},     {TEXT("reload"), double(Model.Reload), double(Real.Reload)},
                           {TEXT("pattern shot"), double(Model.Shot), double(Real.Shot)}, {TEXT("burst"), double(Model.Burst), double(Real.Burst)},
                           {TEXT("frames since a shot"), double(Model.Since), double(Real.Since)}, {TEXT("shots"), double(Model.Shots), double(Real.Shots)},
                           {TEXT("trigger held"), Model.bHeld ? 1.0 : 0.0, Real.bHeld ? 1.0 : 0.0}};
  for (const FField &F : Fields) {
    if (FMath::Abs(F.Model - F.Real) > 1e-6) {
      OutWhy = FString::Printf(TEXT("%s is %g, the model says %g"), F.Name, F.Real, F.Model);
      return false;
    }
  }
  return true;
}

TArray<FVector2D> Flight(const FSpec &Spec, double Pitch, double Dt, int32 Steps) {
  const double Rad = FMath::DegreesToRadians(Pitch);
  FVector2D At(0, 0), V(Spec.Speed * FMath::Cos(Rad), Spec.Speed * FMath::Sin(Rad));
  const FVector2D A(0, Spec.GravityZ);
  TArray<FVector2D> Out;
  for (int32 I = 0; I < Steps; ++I) {
    FVector2D Next = V + A * Dt;
    if (Spec.MaxSpeed > 0 && Next.Size() > Spec.MaxSpeed) {
      Next = Next.GetSafeNormal() * Spec.MaxSpeed;
    }
    At += V * Dt + (Next - V) * (0.5 * Dt);
    V = Next;
    Out.Add(At);
  }
  return Out;
}

bool HeightAt(const FSpec &Spec, double Pitch, double Ahead, double &OutHeight) {
  const double Life = Spec.Life > 0 ? Spec.Life : 10.0;
  const TArray<FVector2D> Path = Flight(Spec, Pitch, StepSeconds, FMath::CeilToInt(Life / StepSeconds));
  FVector2D From(0, 0);
  for (const FVector2D &To : Path) {
    if (To.X >= Ahead && To.X > From.X) {
      OutHeight = FMath::Lerp(From.Y, To.Y, (Ahead - From.X) / (To.X - From.X));
      return true;
    }
    From = To;
  }
  return false;
}

bool ZeroAngle(const FSpec &Spec, double &OutPitch) {
  // The height at the zero range rises with the pitch over 0..45 degrees: bisect for the sight's height.
  double Lo = -10.0, Hi = 45.0, H = 0;
  if (!HeightAt(Spec, Hi, Spec.ZeroRange, H) || H < Spec.SightHeight) {
    return false;
  }
  for (int32 I = 0; I < 60; ++I) {
    const double Mid = 0.5 * (Lo + Hi);
    const bool bReached = HeightAt(Spec, Mid, Spec.ZeroRange, H);
    (bReached && H >= Spec.SightHeight ? Hi : Lo) = Mid;
  }
  OutPitch = Hi;
  return true;
}

double DamageAt(const FSpec &Spec, double Distance) {
  const double Span = FMath::Max(1.0, Spec.FalloffFar - Spec.FalloffNear);
  return Spec.Damage * FMath::Lerp(1.0, Spec.FalloffMin, FMath::Clamp((Distance - Spec.FalloffNear) / Span, 0.0, 1.0));
}

double TimeToKill(const FSpec &Spec, double Distance, int32 &OutShots) {
  const double Each = DamageAt(Spec, Distance);
  OutShots = Each > 0 ? FMath::CeilToInt(Spec.TargetHealth / Each - 1e-9) : MAX_int32;
  if (OutShots == MAX_int32) {
    return TNumericLimits<double>::Max();
  }
  // Fire as fast as the mode allows (held for auto; otherwise pressed on the frame the gun is ready), a reload between
  // magazines, then the last round's flight.
  FState S = Initial(Spec);
  int32 Fired = 0, Frame = 0;
  while (Fired < OutShots && Frame < 100000) {
    const bool bFire = Spec.Mode == EMode::Auto || (!S.bHeld && S.Cooldown <= 1.0);
    Fired += Step(Spec, {bFire, false}, S) ? 1 : 0;
    ++Frame;
  }
  return (Frame - 1) * StepSeconds + Distance / FMath::Max(1.0, Spec.Speed);
}
} // namespace McpWeapon
