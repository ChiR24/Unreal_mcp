// Copyright (c) 2025 EngineWire Contributors
// The three caustic lights of a glass, found by tag, made when missing, set to the sun (McpGlass.h).
#include "Domains/Glass/McpGlass.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceConstant.h"

namespace McpGlass {
namespace {
const TCHAR *const Channels[3] = {TEXT("R"), TEXT("G"), TEXT("B")};
FName GlassTag(const FString &Name) { return FName(*(TEXT("MCP_Glass:") + Name)); }
} // namespace

bool CausticLights(UWorld &World, const FString &Name, bool bCreate, TArray<ADirectionalLight *> &Out, FString &OutAmbiguous) {
  Out.Init(nullptr, 3);
  OutAmbiguous.Reset();
  // One light per channel: a second light carrying a channel's tag would still light the level beside the one set, and
  // one light carrying two would be set twice, keeping only the last; either is refused before anything is changed.
  TArray<FString> Taken[3];
  for (TActorIterator<ADirectionalLight> It(&World); It; ++It) {
    if (!It->Tags.Contains(CausticTag) || !It->Tags.Contains(GlassTag(Name))) {
      continue;
    }
    int32 Carried = 0;
    for (int32 C = 0; C < 3; ++C) {
      if (It->Tags.Contains(FName(Channels[C]))) {
        Out[C] = *It;
        Taken[C].Add(It->GetActorNameOrLabel());
        ++Carried;
      }
    }
    if (Carried > 1) {
      OutAmbiguous = FString::Printf(TEXT("%s carries the caustic tags of %d channels of glass %s: delete it and compile the glass again"), *It->GetActorNameOrLabel(), Carried, *Name);
    }
  }
  for (int32 C = 0; C < 3 && OutAmbiguous.IsEmpty(); ++C) {
    if (Taken[C].Num() > 1) {
      OutAmbiguous = FString::Printf(TEXT("%s all carry the %s caustic tag of glass %s: keep one and compile the glass again"), *FString::Join(Taken[C], TEXT(", ")), Channels[C], *Name);
    }
  }
  if (!OutAmbiguous.IsEmpty()) {
    Out.Init(nullptr, 3);
    return false;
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

AActor *OtherGlass(UWorld &World, const AActor &Glass, const FString &Dir, const FString &Name) {
  const FString AssetName = TEXT("MI_Glass_") + Name;
  // Loaded wherever a mesh in the level wears it: not loaded, nothing here does.
  const UMaterialInterface *Mi = FindObject<UMaterialInstanceConstant>(nullptr, *(Dir / AssetName + TEXT(".") + AssetName));
  for (TActorIterator<AActor> It(&World); It && Mi; ++It) {
    if (*It == &Glass) {
      continue;
    }
    TArray<UStaticMeshComponent *> Meshes;
    It->GetComponents(Meshes);
    for (const UStaticMeshComponent *M : Meshes) {
      for (int32 S = 0; S < M->GetNumMaterials(); ++S) {
        if (M->GetMaterial(S) == Mi) {
          return *It;
        }
      }
    }
  }
  return nullptr;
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
