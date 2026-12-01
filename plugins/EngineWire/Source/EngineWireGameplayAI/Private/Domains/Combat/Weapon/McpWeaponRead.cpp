// Copyright (c) 2025 EngineWire Contributors
// The weapon a request asks for (over the defaults), a projectile's flight, and the weapon a compiled class holds.
#include "Domains/Combat/Weapon/McpWeapon.h"
#include "Domains/Combat/Weapon/McpWeaponVars.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GameFramework/Actor.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/BlueprintGeneratedClass.h"

namespace McpWeapon {
namespace {
template <typename T> bool Number(const TSharedPtr<FJsonObject> &Row, const TCHAR *Field, double Min, double Max, T &Out, FString &OutWhy) {
  double Value = 0;
  if (!Row->TryGetNumberField(Field, Value)) {
    return true;
  }
  if (!(Value >= Min && Value <= Max)) {
    OutWhy = FString::Printf(TEXT("%s must lie in [%g, %g]"), Field, Min, Max);
    return false;
  }
  Out = static_cast<T>(Value);
  return true;
}

// The projectile's Projectile Movement: its own component, or the template in its Blueprint's construction script.
const UProjectileMovementComponent *MovementOf(UClass &Class) {
  const AActor *Cdo = Cast<AActor>(Class.GetDefaultObject());
  const UProjectileMovementComponent *Found = Cdo ? Cdo->FindComponentByClass<UProjectileMovementComponent>() : nullptr;
  for (UBlueprintGeneratedClass *Each = Cast<UBlueprintGeneratedClass>(&Class); !Found && Each; Each = Cast<UBlueprintGeneratedClass>(Each->GetSuperClass())) {
    for (USCS_Node *Node : Each->SimpleConstructionScript ? Each->SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node *>()) {
      Found = Found ? Found : Cast<UProjectileMovementComponent>(Node ? Node->ComponentTemplate : nullptr);
    }
  }
  return Found;
}
} // namespace

FSpec Defaults() {
  FSpec S;
  // A rising pattern that sways a little and steadies: each kick 0.5 to 0.8 degrees up.
  for (int32 I = 0; I < 30; ++I) {
    S.KickPitch.Add(0.5 + 0.3 * FMath::Min(I, 10) / 10.0);
    S.KickYaw.Add(0.25 * FMath::Sin(I * 0.45));
  }
  S.SpreadBase = 0.25;
  return S;
}

bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy) {
  Out = Defaults();
  const FString Mode = GetJsonStringField(Payload, TEXT("mode"), TEXT("auto"));
  if (Mode != TEXT("auto") && Mode != TEXT("semi") && Mode != TEXT("burst")) {
    OutWhy = TEXT("mode must be auto, semi or burst");
    return false;
  }
  Out.Mode = Mode == TEXT("semi") ? EMode::Semi : Mode == TEXT("burst") ? EMode::Burst : EMode::Auto;
  double Reload = Out.ReloadFrames * StepSeconds, Delay = Out.RecoverDelay * StepSeconds;
  if (!Number(Payload, TEXT("rpm"), 30, 2000, Out.Rpm, OutWhy) || !Number(Payload, TEXT("burst"), 2, 10, Out.Burst, OutWhy) ||
      !Number(Payload, TEXT("magazine"), 1, 500, Out.Magazine, OutWhy) || !Number(Payload, TEXT("reloadSeconds"), 0.1, 10, Reload, OutWhy) ||
      !Number(Payload, TEXT("recoverDelay"), 0, 2, Delay, OutWhy) || !Number(Payload, TEXT("recover"), 0, 200, Out.Recover, OutWhy) ||
      !Number(Payload, TEXT("spreadBase"), 0, 20, Out.SpreadBase, OutWhy) || !Number(Payload, TEXT("spreadPerShot"), 0, 10, Out.SpreadPerShot, OutWhy) ||
      !Number(Payload, TEXT("spreadMax"), 0, 30, Out.SpreadMax, OutWhy) || !Number(Payload, TEXT("spreadDecay"), 0, 100, Out.SpreadDecay, OutWhy) ||
      !Number(Payload, TEXT("damage"), 0, 100000, Out.Damage, OutWhy) || !Number(Payload, TEXT("falloffNear"), 0, 100000, Out.FalloffNear, OutWhy) ||
      !Number(Payload, TEXT("falloffFar"), 0, 100000, Out.FalloffFar, OutWhy) || !Number(Payload, TEXT("falloffMin"), 0, 1, Out.FalloffMin, OutWhy) ||
      !Number(Payload, TEXT("speed"), 1000, 500000, Out.Speed, OutWhy) || !Number(Payload, TEXT("life"), 0.1, 30, Out.Life, OutWhy) ||
      !Number(Payload, TEXT("sightHeight"), -100, 100, Out.SightHeight, OutWhy) || !Number(Payload, TEXT("zeroRange"), 100, 100000, Out.ZeroRange, OutWhy) ||
      !Number(Payload, TEXT("range"), 100, 100000, Out.Range, OutWhy) || !Number(Payload, TEXT("targetHealth"), 1, 1000000, Out.TargetHealth, OutWhy)) {
    return false;
  }
  Out.ReloadFrames = FMath::Max(1, FMath::RoundToInt(Reload / StepSeconds));
  Out.RecoverDelay = FMath::RoundToInt(Delay / StepSeconds);
  if (Out.FalloffFar < Out.FalloffNear || Out.SpreadMax < Out.SpreadBase) {
    OutWhy = Out.SpreadMax < Out.SpreadBase ? TEXT("spreadMax is under spreadBase") : TEXT("falloffFar is nearer than falloffNear");
    return false;
  }
  const TArray<TSharedPtr<FJsonValue>> *Pattern = nullptr;
  if (Payload->TryGetArrayField(TEXT("pattern"), Pattern)) {
    if (Pattern->Num() < 1 || Pattern->Num() > MaxPattern) {
      OutWhy = FString::Printf(TEXT("pattern needs 1 to %d kicks"), MaxPattern);
      return false;
    }
    Out.KickPitch.Reset();
    Out.KickYaw.Reset();
    for (const TSharedPtr<FJsonValue> &Each : *Pattern) {
      const TSharedPtr<FJsonObject> Kick = Each.IsValid() ? Each->AsObject() : nullptr;
      double Pitch = 0, Yaw = 0;
      if (!Kick || !Number(Kick, TEXT("pitch"), -20, 20, Pitch, OutWhy) || !Number(Kick, TEXT("yaw"), -20, 20, Yaw, OutWhy)) {
        OutWhy = OutWhy.IsEmpty() ? TEXT("each pattern kick is {pitch, yaw} in degrees") : TEXT("pattern: ") + OutWhy;
        return false;
      }
      Out.KickPitch.Add(Pitch);
      Out.KickYaw.Add(Yaw);
    }
  }
  Out.Fire = GetJsonStringField(Payload, TEXT("fireKey"), Out.Fire);
  Out.Reload = GetJsonStringField(Payload, TEXT("reloadKey"), Out.Reload);
  return true;
}

bool ReadProjectile(UClass &Projectile, FSpec &Spec, FString &OutWhy) {
  const UProjectileMovementComponent *Movement = MovementOf(Projectile);
  if (!Movement || Movement->InitialSpeed <= 0) {
    OutWhy = FString::Printf(TEXT("%s has no Projectile Movement with an initial speed"), *Projectile.GetName());
    return false;
  }
  Spec.Speed = Movement->InitialSpeed;
  Spec.MaxSpeed = Movement->MaxSpeed;
  Spec.GravityZ = Movement->ProjectileGravityScale * Spec.GravityZ;
  const AActor *Cdo = Cast<AActor>(Projectile.GetDefaultObject());
  Spec.Life = Cdo ? Cdo->InitialLifeSpan : 0.0;
  Spec.Projectile = Projectile.GetPathName();
  return true;
}

bool ReadClass(const UClass &Class, FSpec &Out) {
  const McpRecipeSteps::FVars V(Class, Class.GetDefaultObject());
  Out = FSpec();
  int32 Mode = 0;
  UObject *Projectile = nullptr;
  if (const FClassProperty *P = CastField<FClassProperty>(Class.FindPropertyByName(Vars::Projectile))) {
    Projectile = P->GetObjectPropertyValue_InContainer(Class.GetDefaultObject());
  }
  Out.Projectile = Projectile ? Projectile->GetPathName() : FString();
  const bool bOk = V.Scalar(Vars::Mode, Mode) && V.Scalar(Vars::Rpm, Out.Rpm) && V.Scalar(Vars::Burst, Out.Burst) && V.Scalar(Vars::Magazine, Out.Magazine) &&
                   V.Scalar(Vars::ReloadFrames, Out.ReloadFrames) && V.ArrayOf<FDoubleProperty>(Vars::KickPitch, Out.KickPitch) &&
                   V.ArrayOf<FDoubleProperty>(Vars::KickYaw, Out.KickYaw) && V.Scalar(Vars::RecoverDelay, Out.RecoverDelay) && V.Scalar(Vars::Recover, Out.Recover) &&
                   V.Scalar(Vars::SpreadBase, Out.SpreadBase) && V.Scalar(Vars::SpreadPerShot, Out.SpreadPerShot) && V.Scalar(Vars::SpreadMax, Out.SpreadMax) &&
                   V.Scalar(Vars::SpreadDecay, Out.SpreadDecay) && V.Scalar(Vars::Damage, Out.Damage) && V.Scalar(Vars::FalloffNear, Out.FalloffNear) &&
                   V.Scalar(Vars::FalloffFar, Out.FalloffFar) && V.Scalar(Vars::FalloffMin, Out.FalloffMin) && V.Scalar(Vars::Speed, Out.Speed) &&
                   V.Scalar(Vars::GravityZ, Out.GravityZ) && V.Scalar(Vars::MaxSpeed, Out.MaxSpeed) && V.Scalar(Vars::Life, Out.Life) &&
                   V.Scalar(Vars::SightHeight, Out.SightHeight) && V.Scalar(Vars::ZeroRange, Out.ZeroRange) && V.Scalar(Vars::Range, Out.Range) &&
                   V.Scalar(Vars::TargetHealth, Out.TargetHealth) && V.Scalar(Vars::Zero, Out.Zero);
  if (const FStrProperty *P = CastField<FStrProperty>(Class.FindPropertyByName(Vars::FireKey))) {
    Out.Fire = P->GetPropertyValue_InContainer(Class.GetDefaultObject());
  }
  if (const FStrProperty *P = CastField<FStrProperty>(Class.FindPropertyByName(Vars::ReloadKey))) {
    Out.Reload = P->GetPropertyValue_InContainer(Class.GetDefaultObject());
  }
  Out.Mode = static_cast<EMode>(FMath::Clamp(Mode, 0, 2));
  return bOk && Out.Rpm > 0 && Out.Magazine > 0;
}
} // namespace McpWeapon
