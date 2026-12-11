// Copyright (c) 2025 EngineWire Contributors
// The three caustic lights of a glass, found by tag, made when missing, set to the sun (McpGlass.h).
#include "Domains/Glass/McpGlass.h"

#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceConstant.h"

namespace McpGlass {
namespace {
const TCHAR *const Channels[3] = {TEXT("R"), TEXT("G"), TEXT("B")};
FName GlassTag(const FString &Name) { return FName(*(TEXT("MCP_Glass:") + Name)); }
} // namespace

bool CausticLights(UWorld &World, const FString &Name, bool bCreate, TArray<ADirectionalLight *> &Out) {
  Out.Init(nullptr, 3);
  for (TActorIterator<ADirectionalLight> It(&World); It; ++It) {
    if (!It->Tags.Contains(CausticTag) || !It->Tags.Contains(GlassTag(Name))) {
      continue;
    }
    for (int32 C = 0; C < 3; ++C) {
      Out[C] = It->Tags.Contains(FName(Channels[C])) ? *It : Out[C];
    }
  }
  for (int32 C = 0; C < 3 && bCreate; ++C) {
    if (Out[C]) {
      continue;
    }
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transactional;
    ADirectionalLight *L = World.SpawnActor<ADirectionalLight>(Params);
    if (!L) {
      return false;
    }
    L->Tags = {FName(CausticTag), GlassTag(Name), FName(Channels[C])};
    L->SetActorLabel(FString::Printf(TEXT("%s_Caustic%s"), *Name, Channels[C]));
    Out[C] = L;
  }
  return Out[0] && Out[1] && Out[2];
}

void AimCausticLights(const TArray<ADirectionalLight *> &Lights, const FSun &Sun, const FCaustic &Caustic, const TArray<UMaterialInstanceConstant *> &Functions) {
  const UDirectionalLightComponent *From = Cast<UDirectionalLightComponent>(Sun.Light->GetLightComponent());
  for (int32 C = 0; C < 3; ++C) {
    ADirectionalLight *L = Lights[C];
    UDirectionalLightComponent *D = Cast<UDirectionalLightComponent>(L->GetLightComponent());
    if (!D) {
      continue;
    }
    L->Modify();
    D->Modify();
    L->SetActorRotation(Sun.Light->GetActorRotation());
    D->SetMobility(EComponentMobility::Movable);
    // The sun's channel through the atmosphere, times the brightest share of it the glass sends anywhere: the light
    // function (clamped to [0, 1]) carries the share over that maximum.
    D->SetIntensity(float((&Sun.Irradiance.R)[C] * Caustic.Max[C]));
    D->SetLightColor(FLinearColor(C == 0, C == 1, C == 2));
    D->bUseTemperature = false;
    D->SetLightingChannels(false, true, false);
    D->SetLightFunctionMaterial(Functions[C]);
    D->SetLightFunctionFadeDistance(1e8f); // never fades to DisabledBrightness with distance
    D->SetLightFunctionDisabledBrightness(0.f);
    D->SpecularScale = 0.f; // irradiance only: light through glass does not arrive from the sun's direction
    D->SetVolumetricScatteringIntensity(0.f);
    D->bAffectTranslucentLighting = false;
    D->SetCastShadows(true);
    D->SetAtmosphereSunLight(false);
    D->LightSourceAngle = From->LightSourceAngle;
    D->DynamicShadowDistanceMovableLight = From->DynamicShadowDistanceMovableLight;
    D->DynamicShadowCascades = From->DynamicShadowCascades;
    D->MarkRenderStateDirty();
    L->PostEditChange();
  }
}
} // namespace McpGlass
