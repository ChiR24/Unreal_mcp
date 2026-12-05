// Copyright (c) 2025 EngineWire Contributors
// The rig a mood lights the level with: found by the mood's tag, else by kind (the atmosphere's sun and moon lights,
// the level's Sky Light, Sky Atmosphere, height fog and unbound post-process volume), made when missing, so a level
// that already has a sky is lit with it rather than given a second one. The mood's targets are kept as tags on the
// post-process volume, for the audit.
#include "Domains/Lighting/Mood/McpLightingMood.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/SkyLightComponent.h"

namespace McpLightingMood {
namespace {
const TCHAR *const SunRole = TEXT("MoodSun"), *const MoonRole = TEXT("MoodMoon"), *const SkyRole = TEXT("MoodSkyLight"), *const AirRole = TEXT("MoodSkyAtmosphere"),
                   *const FogRole = TEXT("MoodFog"), *const PostRole = TEXT("MoodExposure");

bool Tagged(const AActor &Actor, const TCHAR *Role) { return Actor.Tags.Contains(RigTag) && Actor.Tags.Contains(Role); }

template <typename T> T *Spawn(UWorld &World, const TCHAR *Role, FRig &Rig, UClass *Class = T::StaticClass()) {
  FActorSpawnParameters Params;
  Params.Name = MakeUniqueObjectName(World.PersistentLevel, Class, Role);
  T *Actor = Cast<T>(World.SpawnActor(Class, nullptr, nullptr, Params));
  if (Actor) {
    Actor->SetActorLabel(Role);
    Rig.Made.Add(Role);
  }
  return Actor;
}

void Claim(AActor *Actor, const TCHAR *Role) {
  if (Actor && !Tagged(*Actor, Role)) {
    Actor->Modify();
    Actor->Tags.AddUnique(RigTag);
    Actor->Tags.AddUnique(Role);
  }
}

int32 AtmosphereIndex(const ADirectionalLight &Light) {
  const UDirectionalLightComponent *C = Cast<UDirectionalLightComponent>(Light.GetLightComponent());
  return C && C->IsUsedAsAtmosphereSunLight() ? C->GetAtmosphereSunLightIndex() : -1;
}
} // namespace

bool FindRig(UWorld &World, bool bCreate, FRig &Out, FString &OutWhy) {
  TArray<ADirectionalLight *> Lights;
  for (TActorIterator<AActor> It(&World); It; ++It) {
    AActor *A = *It;
    if (ADirectionalLight *L = Cast<ADirectionalLight>(A)) {
      Lights.Add(L);
      Out.Sun = Tagged(*L, SunRole) ? L : Out.Sun;
      Out.Moon = Tagged(*L, MoonRole) ? L : Out.Moon;
    } else if (ASkyLight *S = Cast<ASkyLight>(A)) {
      Out.Sky = Tagged(*S, SkyRole) || !Out.Sky ? S : Out.Sky;
    } else if (APostProcessVolume *P = Cast<APostProcessVolume>(A)) {
      Out.Post = P->bUnbound && (Tagged(*P, PostRole) || !Out.Post) ? P : Out.Post;
    } else if (A->FindComponentByClass<USkyAtmosphereComponent>()) {
      Out.Atmosphere = Tagged(*A, AirRole) || !Out.Atmosphere ? A : Out.Atmosphere;
    } else if (Cast<AExponentialHeightFog>(A)) {
      Out.Fog = Tagged(*A, FogRole) || !Out.Fog ? A : Out.Fog;
    }
  }
  for (ADirectionalLight *L : Lights) {
    const int32 Index = AtmosphereIndex(*L);
    Out.Sun = !Out.Sun && Index == 0 && L != Out.Moon ? L : Out.Sun;
    Out.Moon = !Out.Moon && Index == 1 && L != Out.Sun ? L : Out.Moon;
  }
  for (ADirectionalLight *L : Lights) {
    if (L != Out.Sun && L != Out.Moon && AtmosphereIndex(*L) >= 0) {
      Out.Extra.Add(L->GetActorNameOrLabel());
    }
  }
  if (!bCreate) {
    return true;
  }
  Out.Sun = Out.Sun ? Out.Sun : Spawn<ADirectionalLight>(World, SunRole, Out);
  Out.Moon = Out.Moon ? Out.Moon : Spawn<ADirectionalLight>(World, MoonRole, Out);
  Out.Sky = Out.Sky ? Out.Sky : Spawn<ASkyLight>(World, SkyRole, Out);
  Out.Post = Out.Post ? Out.Post : Spawn<APostProcessVolume>(World, PostRole, Out);
  Out.Fog = Out.Fog ? Out.Fog : Spawn<AExponentialHeightFog>(World, FogRole, Out);
  if (!Out.Atmosphere) {
    UClass *Class = FindObject<UClass>(nullptr, TEXT("/Script/Engine.SkyAtmosphere"));
    Out.Atmosphere = Class ? Spawn<AActor>(World, AirRole, Out, Class) : nullptr;
  }
  if (!Out.Sun || !Out.Moon || !Out.Sky || !Out.Post || !Out.Fog || !Out.Atmosphere) {
    OutWhy = TEXT("could not make the lighting rig in this level");
    return false;
  }
  Claim(Out.Sun, SunRole);
  Claim(Out.Moon, MoonRole);
  Claim(Out.Sky, SkyRole);
  Claim(Out.Post, PostRole);
  Claim(Out.Fog, FogRole);
  Claim(Out.Atmosphere, AirRole);
  Out.Post->bUnbound = true;
  return true;
}

void WriteMoodTags(FRig &Rig, const FSpec &Spec) {
  APostProcessVolume &Post = *Rig.Post;
  Post.Tags.RemoveAll([](const FName &Tag) { return Tag.ToString().StartsWith(TEXT("Mood:")); });
  const FMood &M = Spec.Mood;
  Post.Tags.Add(FName(*FString::Printf(TEXT("Mood:%s;%g;%g;%g;%g;%d"), *M.Name, M.Key, M.Ratio, M.ElevationLo, M.ElevationHi, M.bWarm ? 1 : 0)));
}

bool ReadMoodTags(const FRig &Rig, FMood &Out, double &OutElevation) {
  for (const FName &Tag : Rig.Post ? Rig.Post->Tags : TArray<FName>()) {
    FString Text = Tag.ToString();
    if (!Text.RemoveFromStart(TEXT("Mood:"))) {
      continue;
    }
    TArray<FString> Parts;
    Text.ParseIntoArray(Parts, TEXT(";"), false);
    if (Parts.Num() != 6 || !FindMood(Parts[0], Out)) {
      return false;
    }
    Out.Key = FCString::Atod(*Parts[1]);
    Out.Ratio = FCString::Atod(*Parts[2]);
    Out.ElevationLo = FCString::Atod(*Parts[3]);
    Out.ElevationHi = FCString::Atod(*Parts[4]);
    Out.bWarm = Parts[5] == TEXT("1");
    OutElevation = Rig.Sun ? -Rig.Sun->GetActorRotation().Pitch : 0;
    return true;
  }
  return false;
}
} // namespace McpLightingMood
