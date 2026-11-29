// Copyright (c) 2025 EngineWire Contributors
// The guard's light and hearing in the level, operation for operation as its Blueprint functions (McpStealthSenseGraphs.cpp)
// do them, so that the two agree to rounding.
//   Light: each visible light component that affects the world: a directional light gives its intensity (lux) unless
//   a trace toward it from the target is blocked; a point or spot light gives its luminous intensity (candela, from its
//   units as the engine converts them) over the distance squared, inside the engine's window to its attenuation radius
//   (or the legacy exponent falloff), a spot also its cone's smooth edge, unless the trace to it is blocked. Anything the
//   light's own actor or the target is made of does not shadow. The sum plus an ambient is the lux.
//   Hearing: a sound of L dB at 1 m is L - 20 log10(d / 1 m) at the guard's ears (spherical spreading); with anything
//   between, it is the louder of that less a wall and of the sound come round along the nav path (spreading over the
//   path's length).
#include "Domains/AI/Stealth/McpStealthWorld.h"

#include "CollisionQueryParams.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace McpStealth {
namespace {
// As LineTraceSingle on Visibility with bIgnoreSelf (the guard) traces.
bool Trace(UWorld &World, const AActor *Guard, const FVector &Start, const FVector &End, FHitResult &Hit) {
  FCollisionQueryParams Params(SCENE_QUERY_STAT(StealthSense), false);
  Params.bReturnPhysicalMaterial = true;
  if (Guard) {
    Params.AddIgnoredActor(Guard);
  }
  return World.LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
}
// Whether the hit is one of the actors that does not block (a null one never matches).
bool Exempt(const FHitResult &Hit, const AActor *A, const AActor *B = nullptr) {
  const AActor *By = Hit.GetActor();
  return By && (By == A || By == B);
}

// A point or spot light's lux at At, before its shadow; false when At is outside its radius.
bool PointLux(const UPointLightComponent &Pt, const FVector &At, double &OutE, FVector &OutEnd) {
  const FVector P = Pt.GetComponentLocation();
  const FVector D = At - P;
  const double Dsq = D.SizeSquared();
  const double R = Pt.AttenuationRadius;
  const double RR = R * R;
  if (!(Dsq < RR)) {
    return false;
  }
  double CosOuter = -1.0, CosInner = 1.0;
  const USpotLightComponent *Spot = Cast<USpotLightComponent>(&Pt);
  if (Spot) {
    const double Inner = FMath::Clamp(static_cast<double>(Spot->InnerConeAngle), 0.0, 88.9) * (UE_DOUBLE_PI / 180.0);
    const double Outer = FMath::Clamp(static_cast<double>(Spot->OuterConeAngle) * (UE_DOUBLE_PI / 180.0), Inner + 0.001, 88.9 * (UE_DOUBLE_PI / 180.0) + 0.001);
    CosOuter = FMath::Cos(Outer);
    CosInner = FMath::Cos(Inner);
  }
  const double I = Pt.Intensity;
  const uint8 Units = static_cast<uint8>(Pt.IntensityUnits); // 3 EV, 4 nits (later engines)
  const double Factor = ULocalLightComponent::GetUnitsConversionFactor(Pt.IntensityUnits, ELightUnits::Candelas, static_cast<float>(CosOuter));
  const double R0 = Pt.SourceRadius, L0 = Pt.SourceLength;
  const double Cd = Units == 3 ? FMath::Pow(2.0, I - 3.0) : Units == 4 ? I * (4.0 * UE_DOUBLE_PI) * R0 * (R0 + 0.5 * L0) / 10000.0 : I * Factor;
  const double Ratio = Dsq / RR;
  OutE = Pt.bUseInverseSquaredFalloff ? Cd * (10000.0 / (Dsq + 1.0)) * FMath::Square(FMath::Clamp(1.0 - FMath::Square(Ratio), 0.0, 1.0))
                                      : I * FMath::Pow(1.0 - FMath::Clamp(Ratio, 0.0, 1.0), static_cast<double>(Pt.LightFalloffExponent));
  if (Spot) {
    const double Along = FVector::DotProduct(D.GetSafeNormal(1.e-4f), Pt.GetForwardVector());
    OutE = OutE * FMath::Square(FMath::Clamp((Along - CosOuter) / (CosInner - CosOuter), 0.0, 1.0));
  }
  OutEnd = P;
  return true;
}
} // namespace

TArray<ULightComponent *> GatherLights(UWorld &World) {
  TArray<ULightComponent *> Out;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    for (UActorComponent *Each : It->K2_GetComponentsByClass(ULightComponent::StaticClass())) {
      Out.Add(Cast<ULightComponent>(Each));
    }
  }
  return Out;
}

double LuxAt(UWorld &World, const AActor *Guard, const TArray<ULightComponent *> &Lights, const FSpec &Spec, const FVector &At, const AActor *Watched) {
  double Lux = Spec.AmbientLux;
  for (const ULightComponent *C : Lights) {
    if (!IsValid(C) || !(C->IsVisible() && C->bAffectsWorld && C->Intensity > 0.0f)) {
      continue;
    }
    double E = 0.0;
    FVector End;
    if (const UDirectionalLightComponent *Sun = Cast<UDirectionalLightComponent>(C)) {
      E = Sun->Intensity;
      End = At - Sun->GetForwardVector() * SunReach;
    } else if (const UPointLightComponent *Pt = Cast<UPointLightComponent>(C)) {
      if (!PointLux(*Pt, At, E, End)) {
        continue;
      }
    } else {
      continue; // rect and sky lights: the ambient stands for them
    }
    FHitResult Hit;
    if (E > 0.0 && C->CastShadows && Trace(World, Guard, At, End, Hit) && !Exempt(Hit, C->GetOwner(), Watched)) {
      E = 0.0;
    }
    Lux = Lux + E;
  }
  return Lux;
}

double SurfaceDbAt(UWorld &World, const AActor *Guard, const FSpec &Spec, const FVector &At, const AActor *Watched) {
  FHitResult Hit;
  if (!Trace(World, Guard, At, At - FVector(0, 0, FloorProbe), Hit) || Exempt(Hit, Watched)) {
    return 0.0;
  }
  const int32 Type = static_cast<int32>(UGameplayStatics::GetSurfaceType(Hit));
  return Spec.SurfaceDb.IsValidIndex(Type) ? Spec.SurfaceDb[Type] : 0.0;
}

double Listen(UWorld &World, const AActor *Guard, const FSpec &Spec, const FVector &At, const FVector &Source, double Level, const AActor *From) {
  if (!Spec.bHear) {
    return 0.0;
  }
  const FVector Ears = At + FVector(0, 0, Spec.EyeHeight);
  const double D = FMath::Max(FVector::Distance(Ears, Source), 100.0);
  double Db = Level - 20.0 * Log10(D / 100.0);
  if (!(Db > Spec.HearAt)) {
    return 0.0;
  }
  FHitResult Hit;
  if (Trace(World, Guard, Ears, Source, Hit) && !Exempt(Hit, From)) {
    Db = Db - Spec.WallDb;
    const UNavigationPath *Path = UNavigationSystemV1::FindPathToLocationSynchronously(&World, At, Source);
    if (Path && Path->IsValid() && !Path->IsPartial()) {
      Db = FMath::Max(Db, Level - 20.0 * Log10(FMath::Max(Path->GetPathLength(), 100.0) / 100.0));
    }
  }
  return Hearing(Spec, Db);
}

double HeardBy(UWorld &World, const FGuard &Guard, const FVector &At, const FVector &Target, double Speed, bool bCrouched, const AActor *Watched) {
  if (!Guard.Spec.bHear) {
    return 0.0;
  }
  const double Level = StepLevel(Guard.Spec, Speed, bCrouched, SurfaceDbAt(World, Guard.Actor, Guard.Spec, Target, Watched));
  return Listen(World, Guard.Actor, Guard.Spec, At, Target, Level, Watched);
}
} // namespace McpStealth
