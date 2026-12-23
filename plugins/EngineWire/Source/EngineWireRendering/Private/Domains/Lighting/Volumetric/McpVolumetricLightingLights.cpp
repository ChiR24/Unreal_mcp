// Copyright (c) 2025 EngineWire Contributors
// The many lights. A local light reaches a surface point inside its attenuation radius (and inside its outer cone
// for a spot, in front of it for a rect light); it costs a shadow there when it casts one and is not static (a static
// light's shadow is baked). Its weight at a point is its brightness under the engine's inverse-square falloff with
// its radius window, (1 - (d/r)^4)^2 / (d^2 + 1). Over budget, the shadow turned off next is the one with the least
// weight for each over-budget point it relieves (a greedy weighted set cover, within a log factor of the best).
#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#if __has_include("RHIGlobals.h") // the RHI globals moved out of RHI.h in 5.3
#include "RHIGlobals.h"
#else
#include "RHI.h"
#endif
#include "RenderUtils.h"
#include "UObject/UnrealType.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpVolumetricLighting {
namespace {
bool Reaches(const ULocalLightComponent &C, const FVector &P, double &OutWeight) {
  const FVector From = C.GetComponentLocation(), To = P - From;
  const double D = To.Size(), R = C.AttenuationRadius;
  if (D >= R) {
    return false;
  }
  const FVector Dir = To / FMath::Max(D, 1e-3);
  if (const USpotLightComponent *Spot = Cast<USpotLightComponent>(&C)) {
    if (FVector::DotProduct(Dir, C.GetForwardVector()) < FMath::Cos(FMath::DegreesToRadians(Spot->OuterConeAngle))) {
      return false;
    }
  } else if (Cast<URectLightComponent>(&C) && FVector::DotProduct(Dir, C.GetForwardVector()) <= 0) {
    return false;
  }
  const double Window = FMath::Square(FMath::Clamp(1.0 - FMath::Pow(D / R, 4.0), 0.0, 1.0));
  const double Metres = D / 100.0;
  OutWeight = C.ComputeLightBrightness() * Window / (Metres * Metres + 1.0);
  return true;
}

FProperty *PostField(const TCHAR *Name) { return FPostProcessSettings::StaticStruct()->FindPropertyByName(Name); }
} // namespace

FOverlap Overlap(UWorld &World, const FPoints &Points, int32 Budget) {
  FOverlap Out;
  Out.Count.Init(0, Points.At.Num());
  for (TActorIterator<ALight> It(&World); It; ++It) {
    const ULocalLightComponent *C = Cast<ULocalLightComponent>(It->GetLightComponent());
    if (!C || !C->IsVisible() || C->Intensity <= 0) {
      continue;
    }
    FLocal L;
    L.Light = *It;
    L.bShadowed = C->CastShadows && C->Mobility != EComponentMobility::Static;
    for (int32 I = 0; I < Points.At.Num(); ++I) {
      double W = 0;
      if (Reaches(*C, Points.At[I], W)) {
        L.Covers.Add(I);
        L.Weight += W;
        Out.Count[I] += L.bShadowed;
      }
    }
    if (L.Covers.Num()) {
      Out.Lights.Add(MoveTemp(L));
    }
  }
  for (const int32 N : Out.Count) {
    Out.Max = FMath::Max(Out.Max, N);
    Out.Over += N > Budget;
  }
  return Out;
}

TArray<ALight *> CullShadows(FOverlap &O, int32 Budget) {
  TArray<ALight *> Culled;
  while (O.Over > 0) {
    int32 Best = INDEX_NONE;
    double BestCost = TNumericLimits<double>::Max();
    for (int32 I = 0; I < O.Lights.Num(); ++I) {
      const FLocal &L = O.Lights[I];
      int32 Relieves = 0;
      for (const int32 P : L.Covers) {
        Relieves += L.bShadowed && O.Count[P] > Budget;
      }
      const double Cost = Relieves ? L.Weight / Relieves : TNumericLimits<double>::Max();
      if (Relieves && Cost < BestCost) {
        Best = I;
        BestCost = Cost;
      }
    }
    if (Best == INDEX_NONE) {
      break;
    }
    FLocal &L = O.Lights[Best];
    L.bShadowed = false;
    Culled.Add(L.Light);
    for (const int32 P : L.Covers) {
      O.Over -= O.Count[P] == Budget + 1;
      --O.Count[P];
    }
  }
  O.Max = 0;
  for (const int32 N : O.Count) {
    O.Max = FMath::Max(O.Max, N);
  }
  return Culled;
}

bool CanMegaLights() {
  // MegaLights traces its shadows: it needs hardware ray tracing on, and this engine must have it at all.
  return IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.EnableForProject")) && PostField(TEXT("bMegaLights")) && GRHISupportsRayTracing && IsRayTracingEnabled();
}

bool MegaLightsOn(const APostProcessVolume *Post) {
  const FBoolProperty *On = CastField<FBoolProperty>(PostField(TEXT("bMegaLights")));
  const FBoolProperty *Over = CastField<FBoolProperty>(PostField(TEXT("bOverride_bMegaLights")));
  if (Post && On && Over && Over->GetPropertyValue_InContainer(&Post->Settings)) {
    return On->GetPropertyValue_InContainer(&Post->Settings);
  }
  const IConsoleVariable *Project = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.EnableForProject"));
  return Project && Project->GetInt() != 0;
}

bool SetMegaLights(APostProcessVolume &Post, bool bOn) {
  FBoolProperty *On = CastField<FBoolProperty>(PostField(TEXT("bMegaLights")));
  FBoolProperty *Over = CastField<FBoolProperty>(PostField(TEXT("bOverride_bMegaLights")));
  if (!On || !Over) {
    return false;
  }
  Over->SetPropertyValue_InContainer(&Post.Settings, true);
  On->SetPropertyValue_InContainer(&Post.Settings, bOn);
  return true;
}

ALight *FindKey(UWorld &World, const FString &Name) {
  ALight *Best = nullptr;
  double Brightest = -1;
  for (TActorIterator<ALight> It(&World); It; ++It) {
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
      continue;
    }
    if (!Name.IsEmpty()) {
      if (It->GetActorNameOrLabel().Equals(Name, ESearchCase::IgnoreCase) || It->GetName().Equals(Name, ESearchCase::IgnoreCase)) {
        return *It;
      }
      continue;
    }
    const UDirectionalLightComponent *D = Cast<UDirectionalLightComponent>(It->GetLightComponent());
    if (!D) {
      continue;
    }
    // The atmosphere's sun first, then the brightest.
    const double Score = (D->IsUsedAsAtmosphereSunLight() && D->GetAtmosphereSunLightIndex() == 0 ? 1e12 : 0) + D->Intensity;
    if (Score > Brightest) {
      Best = *It;
      Brightest = Score;
    }
  }
  return Best;
}

AExponentialHeightFog *FindFog(UWorld &World) {
  AExponentialHeightFog *First = nullptr;
  for (TActorIterator<AExponentialHeightFog> It(&World); It; ++It) {
    if (It->Tags.Contains(Tag)) {
      return *It;
    }
    First = First ? First : *It;
  }
  return First;
}
APostProcessVolume *FindPost(UWorld &World) {
  for (TActorIterator<APostProcessVolume> It(&World); It; ++It) {
    if (It->bUnbound && It->bEnabled) {
      return *It;
    }
  }
  return nullptr;
}

bool LumenOn(const APostProcessVolume *Post, FString &OutWhy) {
  const FPostProcessSettings *S = Post ? &Post->Settings : nullptr;
  const IConsoleVariable *Gi = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"));
  const IConsoleVariable *Refl = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ReflectionMethod"));
  const bool bGi = S && S->bOverride_DynamicGlobalIlluminationMethod ? S->DynamicGlobalIlluminationMethod == EDynamicGlobalIlluminationMethod::Lumen : Gi && Gi->GetInt() == 1;
  const bool bRefl = S && S->bOverride_ReflectionMethod ? S->ReflectionMethod == EReflectionMethod::Lumen : Refl && Refl->GetInt() == 1;
  // Software Lumen traces mesh distance fields; hardware Lumen traces the ray tracing scene.
  const IConsoleVariable *Fields = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GenerateMeshDistanceFields"));
  const bool bTraced = (Fields && Fields->GetInt() != 0) || IsRayTracingEnabled();
  TArray<FString> Why;
  if (!bGi) {
    Why.Add(TEXT("global illumination is not Lumen"));
  }
  if (!bRefl) {
    Why.Add(TEXT("reflections are not Lumen"));
  }
  if (!bTraced) {
    Why.Add(TEXT("the project generates no mesh distance fields and has no hardware ray tracing, so Lumen has nothing to trace"));
  }
  OutWhy = Why.Num() ? FString::Join(Why, TEXT("; ")) : TEXT("Lumen global illumination and reflections, with a scene to trace");
  return Why.Num() == 0;
}
} // namespace McpVolumetricLighting
