// Copyright (c) 2025 EngineWire Contributors
// The sun the caustics come from, and the light it brings to the ground (McpGlass.h, FSun).
#include "Domains/Glass/McpGlass.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"

#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/SkyAtmosphereComponent.h"
#include "UObject/UObjectIterator.h"

namespace McpGlass {
bool FindSun(UWorld &World, FSun &Out, FString &OutWhy) {
  McpLightingMood::FRig Rig;
  FString Ignored;
  ADirectionalLight *Sun = McpLightingMood::FindRig(World, false, Rig, Ignored) ? Rig.Sun : nullptr;
  double Brightest = -1;
  for (TActorIterator<ADirectionalLight> It(&World); !Sun && It; ++It) {
    const UDirectionalLightComponent *C = Cast<UDirectionalLightComponent>(It->GetLightComponent());
    if (C && !It->Tags.Contains(CausticTag) && C->IsVisible() && C->Intensity > Brightest) {
      Brightest = C->Intensity;
      Out.Light = *It;
    }
  }
  Out.Light = Sun ? Sun : Out.Light;
  UDirectionalLightComponent *C = Out.Light ? Cast<UDirectionalLightComponent>(Out.Light->GetLightComponent()) : nullptr;
  if (!C) {
    OutWhy = TEXT("the level has no directional light for the caustics to come from (compile a lighting mood first)");
    return false;
  }
  Out.Dir = FVector3d(C->GetDirection()).GetSafeNormal();
  Out.HalfAngle = FMath::DegreesToRadians(0.5 * C->LightSourceAngle);
  Out.Irradiance = C->GetColoredLightBrightness();
  // An atmosphere sun reaches the ground through the atmosphere's transmittance toward it, which the renderer sets on
  // the light each frame from the atmosphere's own setup (FAtmosphereSetup::GetTransmittanceAtGroundLevel). The same
  // setup on the game thread gives it here, whether or not a frame has been drawn since the light last changed.
  if (C->IsUsedAsAtmosphereSunLight()) {
    for (TObjectIterator<USkyAtmosphereComponent> It; It; ++It) {
      if (It->GetWorld() == &World && It->IsRegistered() && It->IsVisible()) {
        const FLinearColor T = It->GetAtmosphereTransmitanceOnGroundAtPlanetTop(C);
        Out.Irradiance = FLinearColor(Out.Irradiance.R * T.R, Out.Irradiance.G * T.G, Out.Irradiance.B * T.B, 1);
        break;
      }
    }
  }
  return true;
}
} // namespace McpGlass
