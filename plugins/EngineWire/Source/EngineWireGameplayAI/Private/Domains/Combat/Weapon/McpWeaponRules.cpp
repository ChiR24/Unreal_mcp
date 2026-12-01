// Copyright (c) 2025 EngineWire Contributors
// The weapon judged by its model.
//   rate: auto held (or semi pressed the frame the gun is ready) for a minute with rounds to spare fires its rpm,
//     within a round (semi capped at 1800, a press needing a frame up between).
//   burst: one press of a burst gun fires its burst and no more, a cooldown apart.
//   recoil: no kick over maxKick degrees, and a magazine held down climbs at most maxClimb.
//   recovery: after a magazine the view settles back within recoverSeconds.
//   spread: the base cone is at most the widest; the first round lands within targetRadius at the zero range.
//   falloff: near before far, the floor in [0, 1]. kill: a magazine kills a target at every tenth of the range.
//   zero: the held pitch puts the round on the line of sight at the zero range (within half a cm).
//   reach: the round covers the range within its life.
#include "Domains/Combat/Weapon/McpWeaponRules.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpWeapon {
FBars BarsOf(const TSharedPtr<FJsonObject> &Payload) {
  FBars B;
  B.MaxKick = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxKick"), B.MaxKick), 0.1, 30.0);
  B.MaxClimb = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxClimb"), B.MaxClimb), 1.0, 180.0);
  B.RecoverSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("recoverSeconds"), B.RecoverSeconds), 0.1, 30.0);
  B.TargetRadius = FMath::Clamp(GetJsonNumberField(Payload, TEXT("targetRadius"), B.TargetRadius), 1.0, 1000.0);
  return B;
}

void JudgeData(const FSpec &Spec, const FBars &Bars, FMcpRuleJudge &Judge, const TSharedPtr<FJsonObject> &Out) {
  // rate
  if (Spec.Mode != EMode::Burst) {
    FSpec Endless = Spec;
    Endless.Magazine = 1000000;
    FState S = Initial(Endless);
    int32 Shots = 0;
    for (int32 F = 0; F < 3600; ++F) {
      Shots += Step(Endless, {Spec.Mode == EMode::Auto || (!S.bHeld && S.Cooldown <= 1.0), false}, S) ? 1 : 0;
    }
    const double Want = Spec.Mode == EMode::Semi ? FMath::Min(Spec.Rpm, 1800.0) : Spec.Rpm;
    Judge(TEXT("rate"), FMath::Abs(Shots - Want) <= 1.0, FString::Printf(TEXT("a minute of fire is %d rounds, the rate is %g"), Shots, Want));
    Out->SetNumberField(TEXT("roundsPerMinute"), Shots);
  } else {
    FState S = Initial(Spec);
    TArray<int32> At;
    for (int32 F = 0; F < 600; ++F) {
      if (Step(Spec, {F == 0, false}, S)) {
        At.Add(F);
      }
    }
    bool bSpaced = At.Num() == FMath::Min(Spec.Burst, Spec.Magazine);
    for (int32 I = 1; bSpaced && I < At.Num(); ++I) {
      bSpaced = FMath::Abs(At[I] - At[I - 1] - Spec.FramesPerShot()) < 1.0;
    }
    Judge(TEXT("burst"), bSpaced, FString::Printf(TEXT("one press fires %d rounds, the burst is %d"), At.Num(), Spec.Burst));
  }
  // recoil and recovery
  for (int32 I = 0; I < Spec.KickPitch.Num(); ++I) {
    const double Kick = FVector2D(Spec.KickPitch[I], Spec.KickYaw.IsValidIndex(I) ? Spec.KickYaw[I] : 0.0).Size();
    Judge(TEXT("recoil"), Kick <= Bars.MaxKick, FString::Printf(TEXT("kick %d is %.2f degrees, over %.2f"), I + 1, Kick, Bars.MaxKick));
  }
  FState S = Initial(Spec);
  double Climb = 0;
  int32 Fired = 0, Last = 0, Settled = INDEX_NONE;
  for (int32 F = 0; F < 100000 && Settled == INDEX_NONE; ++F) {
    const bool bFire = Fired < Spec.Magazine && (Spec.Mode == EMode::Auto || (!S.bHeld && S.Cooldown <= 1.0));
    if (Step(Spec, {bFire, false}, S)) {
      ++Fired;
      Last = F;
    }
    Climb = FMath::Max(Climb, S.RecoilPitch);
    Settled = Fired == Spec.Magazine && F > Last && FMath::Abs(S.RecoilPitch) < 0.01 && FMath::Abs(S.RecoilYaw) < 0.01 ? F : INDEX_NONE;
  }
  const double Back = Settled == INDEX_NONE ? TNumericLimits<double>::Max() : (Settled - Last) * StepSeconds;
  Judge(TEXT("recoil"), Climb <= Bars.MaxClimb, FString::Printf(TEXT("a magazine held down climbs %.1f degrees, over %.1f"), Climb, Bars.MaxClimb));
  Judge(TEXT("recovery"), Back <= Bars.RecoverSeconds, FString::Printf(TEXT("after a magazine the view takes %.2f s to settle, over %.2f"), Back, Bars.RecoverSeconds));
  Out->SetNumberField(TEXT("climb"), Climb);
  Out->SetNumberField(TEXT("settleSeconds"), Settled == INDEX_NONE ? -1.0 : Back);
  // spread, falloff, kill
  const double FirstRadius = FMath::Tan(FMath::DegreesToRadians(Spec.SpreadBase)) * Spec.ZeroRange;
  Judge(TEXT("spread"), Spec.SpreadBase <= Spec.SpreadMax, TEXT("the base spread is wider than the widest"));
  Judge(TEXT("spread"), FirstRadius <= Bars.TargetRadius, FString::Printf(TEXT("the first round may land %.0f cm off at %.0f cm, over %.0f"), FirstRadius, Spec.ZeroRange, Bars.TargetRadius));
  Judge(TEXT("falloff"), Spec.FalloffNear <= Spec.FalloffFar && Spec.FalloffMin >= 0 && Spec.FalloffMin <= 1, TEXT("falloff needs near before far and a floor in [0, 1]"));
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (int32 K = 1; K <= 10; ++K) {
    const double D = Spec.Range * K / 10.0;
    int32 Shots = 0;
    const double Ttk = TimeToKill(Spec, D, Shots);
    Judge(TEXT("kill"), Shots <= Spec.Magazine, FString::Printf(TEXT("at %.0f cm a target of %.0f takes %d rounds, more than a magazine of %d"), D, Spec.TargetHealth, Shots, Spec.Magazine));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("distance"), D);
    Row->SetNumberField(TEXT("damage"), DamageAt(Spec, D));
    Row->SetNumberField(TEXT("shots"), Shots);
    Row->SetNumberField(TEXT("seconds"), Ttk);
    double H = 0;
    if (HeightAt(Spec, Spec.Zero, D, H)) {
      Row->SetNumberField(TEXT("drop"), H - Spec.SightHeight);
    }
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  Out->SetArrayField(TEXT("table"), Rows);
  // zero and reach
  double H = 0, Best = 0;
  const bool bCan = ZeroAngle(Spec, Best);
  const bool bAt = HeightAt(Spec, Spec.Zero, Spec.ZeroRange, H);
  Judge(TEXT("zero"), bCan && bAt && FMath::Abs(H - Spec.SightHeight) <= 0.5,
        !bCan ? FString::Printf(TEXT("no pitch up to 45 degrees carries the round to %.0f cm"), Spec.ZeroRange)
              : FString::Printf(TEXT("the held pitch %.4f puts the round %.1f cm off the line of sight at %.0f cm (zero is %.4f)"), Spec.Zero, bAt ? H - Spec.SightHeight : 0.0,
                                Spec.ZeroRange, Best));
  const double Time = Spec.Projectile.IsEmpty() ? 1.1 * Spec.Range / Spec.Speed : (Spec.Life > 0 ? Spec.Life : 30.0);
  const TArray<FVector2D> Path = Flight(Spec, Spec.Zero, StepSeconds, FMath::CeilToInt(Time / StepSeconds));
  const double Covered = Path.Num() > 0 ? Path.Last().X : 0.0;
  Judge(TEXT("reach"), Covered >= Spec.Range, FString::Printf(TEXT("the round covers %.0f cm before it ends, short of the range %.0f"), Covered, Spec.Range));
  Out->SetNumberField(TEXT("zero"), Best);
}
} // namespace McpWeapon
