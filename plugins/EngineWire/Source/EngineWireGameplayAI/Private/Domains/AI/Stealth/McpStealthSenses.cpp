// Copyright (c) 2025 EngineWire Contributors
// The guard's light and hearing in the level, operation for operation as its Blueprint functions (McpStealthSenseGraphs.cpp)
// do them, so that the two agree to rounding.
//   Light: each visible light component that affects the world: a directional light gives its intensity (lux) unless
//   a trace toward it from the target is blocked; a point or spot light gives its luminous intensity (candela, from its
//   units as the engine converts them) over the distance squared, inside the engine's window to its attenuation radius
//   (or the legacy exponent falloff), a spot also its cone's smooth edge, unless the trace to it is blocked. Anything the
//   light's own actor or the target is made of does not shadow. A rect light lights only what is in front of it: its
//   luminance (its brightness as the engine converts its units, over its area) times the cosine-weighted solid angle
//   of the part of the rect its barn doors leave visible (Lambert's polygon formula, clipped to the hemisphere of a
//   target facing that part's centre), inside the same window, unless the trace to its centre is blocked. The sum plus
//   an ambient (which stands for sky light) is the lux at a point; the light on the target's body is the mean of the lux
//   at points spaced evenly up it (BodyPoint), so a body half in shadow is half lit.
//   Hearing: a sound of L dB at 1 m is L - 20 log10(d / 1 m) at the guard's ears (spherical spreading); with anything
//   between, it is the louder of that less a wall's loss for each thing in the way and of the sound come round along
//   the nav path (spreading over the path's length).
#include "Domains/AI/Stealth/McpStealthWorld.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "CollisionQueryParams.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/RectLightComponent.h"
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

// A rect light's lux at At, before its shadow; false when At is outside its radius or behind it. The visible rect is
// GetRect's in RectLight.ush, in its axes (x the light's left, y its up, z toward the target's side of the light).
bool RectLux(const URectLightComponent &Rc, const FVector &At, double &OutE, FVector &OutEnd) {
  const FVector P = Rc.GetComponentLocation();
  const FVector ToLight = P - At;
  const double Dsq = ToLight.SizeSquared();
  const double R = Rc.AttenuationRadius;
  const double RR = R * R;
  const FVector Ax1 = Rc.GetUpVector(), Ax2 = -Rc.GetForwardVector();
  const FVector Ax0 = FVector::CrossProduct(Ax1, Ax2);
  const double Sz = FVector::DotProduct(Ax2, ToLight);
  if (!(Dsq < RR) || Sz <= 0.0) {
    return false;
  }
  const double W = FMath::Max(1.0, static_cast<double>(Rc.SourceWidth)), H = FMath::Max(1.0, static_cast<double>(Rc.SourceHeight));
  double MinX = -0.5 * W, MaxX = 0.5 * W, MinY = -0.5 * H, MaxY = 0.5 * H;
  const double CosT = FMath::Cos(FMath::Clamp(static_cast<double>(Rc.BarnDoorAngle), 0.0, 88.0) * (UE_DOUBLE_PI / 180.0));
  if (CosT > 0.035) {
    const double Len = FMath::Max(0.1, static_cast<double>(Rc.BarnDoorLength));
    const double Depth = FMath::Min(Sz, CosT * Len);
    const double Db = FMath::Sqrt(1.0 - CosT * CosT) * Len * (Depth / FMath::Max(0.0001, CosT * Len));
    const double CosEta = FMath::Max(Sz - Depth, 0.001);
    const auto Side = [&](double S, double Ext, double &Min, double &Max) {
      const double Sign = FMath::Sign(S);
      const double Clamped = Sign * FMath::Max(FMath::Abs(S), Ext + Db);
      const double Ds = Depth * (FMath::Abs(Clamped - Sign * (Ext + Db)) / CosEta);
      Min = FMath::Clamp(-Ext + (Ds - Db) * FMath::Max(0.0, -Sign), -Ext, Ext);
      Max = FMath::Clamp(Ext - (Ds - Db) * FMath::Max(0.0, Sign), -Ext, Ext);
    };
    Side(FVector::DotProduct(Ax0, ToLight), 0.5 * W, MinX, MaxX);
    Side(FVector::DotProduct(Ax1, ToLight), 0.5 * H, MinY, MaxY);
  }
  if (MaxX - MinX <= 0.0 || MaxY - MinY <= 0.0) {
    return false; // the barn doors hide it
  }
  const FVector Origin = ToLight - Ax0 * (0.5 * (MinX + MaxX)) - Ax1 * (0.5 * (MinY + MaxY));
  const double Ex = 0.5 * (MaxX - MinX), Ey = 0.5 * (MaxY - MinY);
  const FVector Corners[4] = {Origin - Ax0 * Ex - Ax1 * Ey, Origin + Ax0 * Ex - Ax1 * Ey, Origin + Ax0 * Ex + Ax1 * Ey, Origin - Ax0 * Ex + Ax1 * Ey};
  const FVector N = Origin.GetSafeNormal(1.e-8f);
  TArray<FVector, TInlineAllocator<8>> Clipped;
  for (int32 I = 0; I < 4; ++I) {
    const FVector &A = Corners[I], &B = Corners[(I + 1) % 4];
    const double Da = FVector::DotProduct(A, N), Dn = FVector::DotProduct(B, N);
    if (Da >= 0.0) {
      Clipped.Add(A);
    }
    if ((Da >= 0.0) != (Dn >= 0.0)) {
      Clipped.Add(A + (B - A) * (Da / (Da - Dn)));
    }
  }
  double Sum = 0.0;
  for (int32 I = 0; I < Clipped.Num(); ++I) {
    const FVector &A = Clipped[I], &B = Clipped[(I + 1) % Clipped.Num()];
    const double Cos = FMath::Clamp(FVector::DotProduct(A.GetSafeNormal(1.e-8f), B.GetSafeNormal(1.e-8f)), -1.0, 1.0);
    Sum = Sum + FMath::Acos(Cos) * FVector::DotProduct(FVector::CrossProduct(A, B).GetSafeNormal(1.e-8f), N);
  }
  // Its brightness as URectLightComponent::ComputeLightBrightness gives it (cd per m2 times cm2), over its area.
  const double I = Rc.Intensity;
  const uint8 Units = static_cast<uint8>(Rc.IntensityUnits); // 3 EV, 4 nits (later engines)
  const double Raw = static_cast<double>(Rc.SourceWidth) * static_cast<double>(Rc.SourceHeight);
  const double Bright = Units == 1 ? I * 10000.0 : Units == 2 ? I * (10000.0 / UE_DOUBLE_PI) : Units == 3 ? FMath::Pow(2.0, I) * 10000.0 : Units == 4 ? I * Raw : I * 16.0;
  OutE = Bright / (W * H) * (0.5 * FMath::Abs(Sum)) * FMath::Square(FMath::Clamp(1.0 - FMath::Square(Dsq / RR), 0.0, 1.0));
  OutEnd = P;
  return true;
}
} // namespace

// The things between Ears and Source, nearest first: each blocking actor once (the guard and From never), so many
// LineTraceSingles each ignoring those found before, at most MaxWalls; a hit on no actor ends the count.
int32 Crossings(const AActor &Actor, const FVector &Ears, const FVector &Source) {
  const FVector Dir = (Source - Ears).GetSafeNormal();
  int32 Count = 0;
  for (UActorComponent *Each : Actor.K2_GetComponentsByClass(UPrimitiveComponent::StaticClass())) {
    UPrimitiveComponent *Part = Cast<UPrimitiveComponent>(Each);
    if (!Part || !Part->K2_IsQueryCollisionEnabled() || Part->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block) {
      continue;
    }
    FVector From = Ears;
    for (int32 K = 0; K < MaxWalls; ++K) {
      FVector At, Normal;
      FName Bone;
      FHitResult Hit;
      if (!Part->K2_LineTraceComponent(From, Source, true, false, false, At, Normal, Bone, Hit) || Hit.bStartPenetrating) {
        break;
      }
      ++Count;
      From = At + Dir * CrossStep;
    }
  }
  return Count;
}

int32 WallsBetween(UWorld &World, const AActor *Guard, const FVector &Ears, const FVector &Source, const AActor *From) {
  FCollisionQueryParams Params(SCENE_QUERY_STAT(StealthSense), false);
  Params.bReturnPhysicalMaterial = true;
  for (const AActor *Ignored : {Guard, From}) {
    if (Ignored) {
      Params.AddIgnoredActor(Ignored);
    }
  }
  int32 Walls = 0;
  bool bMore = true;
  FHitResult Hit;
  while (bMore && Walls < MaxWalls && World.LineTraceSingleByChannel(Hit, Ears, Source, ECC_Visibility, Params)) {
    bMore = Hit.GetActor() != nullptr;
    Walls += bMore ? FMath::Max(1, Crossings(*Hit.GetActor(), Ears, Source)) : 1;
    if (bMore) {
      Params.AddIgnoredActor(Hit.GetActor());
    }
  }
  return FMath::Min(Walls, MaxWalls);
}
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
    } else if (const URectLightComponent *Rc = Cast<URectLightComponent>(C)) {
      if (!RectLux(*Rc, At, E, End)) {
        continue;
      }
    } else {
      continue; // a sky light: the ambient stands for it
    }
    FHitResult Hit;
    if (E > 0.0 && C->CastShadows && Trace(World, Guard, At, End, Hit) && !Exempt(Hit, C->GetOwner(), Watched)) {
      E = 0.0;
    }
    Lux = Lux + E;
  }
  return Lux;
}

double BodyLux(UWorld &World, const AActor *Guard, const TArray<ULightComponent *> &Lights, const FSpec &Spec, const FVector &Centre, double HalfHeight, const AActor *Watched) {
  double Sum = 0.0;
  for (int32 K = 0; K <= Spec.LightSamples - 1; ++K) {
    Sum = Sum + LuxAt(World, Guard, Lights, Spec, BodyPoint(Spec, Centre, HalfHeight, K), Watched);
  }
  return Sum / static_cast<double>(Spec.LightSamples);
}

int32 SurfaceTypeAt(UWorld &World, const AActor *Guard, const FVector &At, const AActor *Watched) {
  FHitResult Hit;
  if (!Trace(World, Guard, At, At - FVector(0, 0, FloorProbe), Hit) || Exempt(Hit, Watched)) {
    return INDEX_NONE;
  }
  return static_cast<int32>(UGameplayStatics::GetSurfaceType(Hit));
}

double SurfaceDbAt(UWorld &World, const AActor *Guard, const FSpec &Spec, const FVector &At, const AActor *Watched) {
  const int32 Type = SurfaceTypeAt(World, Guard, At, Watched);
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
  const int32 Walls = WallsBetween(World, Guard, Ears, Source, From);
  if (Walls > 0) {
    Db = Db - Spec.WallDb * Walls;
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
