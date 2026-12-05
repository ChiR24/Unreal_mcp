// Copyright (c) 2025 EngineWire Contributors
// audit_volumetric_lighting: the level's air and lights held to their targets, writing nothing. medium: volumetric fog
// on, its density read back as a visibility within 5% of the target and its anisotropy within 0.01; shafts: the key's
// in-scattered share of the rendered frame within 30% of the target (at least 0.02); shadows: no surface point in view
// under more shadowed local lights than the budget, unless MegaLights takes them; megalights: on only where the
// renderer has the hardware ray tracing it needs; lumen: Lumen global illumination and reflections with a scene to
// trace, when asked for; looks: the air's kept looks (or those lookNames names) drawn again and judged with FLIP.
#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"

namespace McpVolumetricLighting {
namespace {
struct FRules {
  TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Violations;
  int32 Failed = 0;
  void Check(const TCHAR *Rule, bool bChecked, bool bPass, const FString &Detail) {
    const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
    R->SetBoolField(TEXT("checked"), bChecked);
    R->SetBoolField(TEXT("failed"), bChecked && !bPass);
    R->SetStringField(TEXT("detail"), Detail);
    Rules->SetObjectField(Rule, R);
    if (bChecked && !bPass) {
      ++Failed;
      const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
      V->SetStringField(TEXT("rule"), Rule);
      V->SetStringField(TEXT("detail"), Detail);
      Violations.Add(MakeShared<FJsonValueObject>(V));
    }
  }
};
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  AExponentialHeightFog *Fog = FindFog(World);
  FSpec Spec;
  const FString Named = GetJsonStringField(Payload, TEXT("medium"));
  if (!Named.IsEmpty()) {
    if (!ReadSpec(Payload, Spec, OutWhy)) {
      OutCode = TEXT("INVALID_ARGUMENT");
      return nullptr;
    }
  } else if (!Fog || !ReadTargets(*Fog, Spec)) {
    OutWhy = TEXT("the level has no compiled volumetric lighting: give medium, or run compile_volumetric_lighting");
    OutCode = TEXT("NOT_COMPILED");
    return nullptr;
  }
  Spec.KeyName = GetJsonStringField(Payload, TEXT("keyLight"));
  McpLightingMood::FSpec ViewSpec;
  McpLightingMood::FView View;
  if (!McpLightingMood::ReadView(Payload, ViewSpec, OutWhy) || !McpLightingMood::ResolveView(ViewSpec, View, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  ALight *Key = FindKey(World, Spec.KeyName);
  APostProcessVolume *Post = FindPost(World);
  const UExponentialHeightFogComponent *F = Fog ? Fog->GetComponent() : nullptr;
  const FMedium &M = Spec.Medium;

  FRules R;
  const double Visibility = F ? VisibilityFor(F->FogDensity, F->VolumetricFogExtinctionScale) : 0;
  const double G = F ? F->VolumetricFogScatteringDistribution : 0;
  // The falloff (the medium's half height) and the albedo as well: a custom medium is judged on all it was compiled with.
  const double Falloff = FalloffFor(M.HalfHeight);
  const FColor Albedo = M.Albedo.ToFColor(true);
  const bool bFalloff = F && FMath::Abs(F->FogHeightFalloff - Falloff) <= 0.01 * Falloff + 1e-6;
  const bool bAlbedo = F && FMath::Abs(F->VolumetricFogAlbedo.R - Albedo.R) <= 1 && FMath::Abs(F->VolumetricFogAlbedo.G - Albedo.G) <= 1 &&
                       FMath::Abs(F->VolumetricFogAlbedo.B - Albedo.B) <= 1;
  R.Check(TEXT("medium"), true, F && F->bEnableVolumetricFog && FMath::Abs(Visibility / M.Visibility - 1) <= 0.05 && FMath::Abs(G - M.Anisotropy) <= 0.01 && bFalloff && bAlbedo,
          !F ? FString(TEXT("no height fog")) : FString::Printf(TEXT("volumetric fog %s, visibility %.0f m (%s asks %.0f), anisotropy %.2f (asks %.2f), height falloff %.4f (asks %.4f), albedo %s (asks %s)"),
                                                                F->bEnableVolumetricFog ? TEXT("on") : TEXT("off"), Visibility, *M.Name, M.Visibility, G, M.Anisotropy,
                                                                F->FogHeightFalloff, Falloff, *F->VolumetricFogAlbedo.ToHex(), *Albedo.ToHex()));

  const bool bRenders = FApp::CanEverRender();
  // Shadow scalability Low sets r.VolumetricFog 0: the renderer then draws no volumetric fog at all, so a share measured
  // there is the renderer's setting, not the level's air.
  const IConsoleVariable *FogVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricFog"));
  const bool bFogDrawn = !FogVar || FogVar->GetInt() != 0;
  const double Share = bRenders && bFogDrawn && Key && F ? ShaftShare(World, *Key, View.Location, View.Rotation, View.Fov) : 0;
  R.Check(TEXT("shafts"), bRenders && bFogDrawn && Key && F, FMath::Abs(Share - M.Shafts) <= FMath::Max(0.3 * M.Shafts, 0.02),
          bFogDrawn ? FString::Printf(TEXT("the key scatters %.1f%% of the frame's light in the air (%.1f%% asked)"), 100 * Share, 100 * M.Shafts)
                    : FString(TEXT("not measured: this editor draws no volumetric fog (r.VolumetricFog 0, which Shadow scalability Low sets); "
                                   "system_control set_scalability Shadow 2 or higher draws it")));

  const FPoints Points = bRenders ? SurfacePoints(World, View.Location, View.Rotation, View.Fov, FIntPoint(128, 72)) : FPoints();
  FOverlap O = Overlap(World, Points, Spec.ShadowBudget);
  const bool bMega = MegaLightsOn(Post), bCanMega = CanMegaLights();
  R.Check(TEXT("shadows"), bRenders && Points.At.Num() > 0, O.Over == 0 || (bMega && bCanMega),
          FString::Printf(TEXT("at most %d shadowed local lights over a surface point, %d points over the budget of %d%s"), O.Max, O.Over, Spec.ShadowBudget,
                          bMega && bCanMega ? TEXT(", MegaLights takes them") : TEXT("")));
  R.Check(TEXT("megalights"), bMega, bCanMega, bCanMega ? TEXT("MegaLights on, with hardware ray tracing") : TEXT("MegaLights is on, but this renderer has no hardware ray tracing: its lights fall back"));
  FString LumenWhy;
  const bool bLumen = LumenOn(Post, LumenWhy);
  R.Check(TEXT("lumen"), Spec.bLumen, bLumen, LumenWhy);
  int32 Judged = 0, Changed = 0;
  FString LooksDetail;
  const TSharedPtr<FJsonObject> Looks = McpLightingMood::JudgeLooks(World, Payload, LookName(M), Judged, Changed, LooksDetail);
  R.Check(TEXT("looks"), Judged > 0, Changed == 0, LooksDetail);

  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("verdict"), !bRenders ? TEXT("inconclusive") : R.Failed ? TEXT("fail") : !bFogDrawn ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetNumberField(TEXT("failed"), R.Failed);
  Out->SetStringField(TEXT("medium"), M.Name);
  Out->SetNumberField(TEXT("visibility"), Visibility);
  Out->SetNumberField(TEXT("anisotropy"), G);
  Out->SetNumberField(TEXT("shaftShare"), Share);
  Out->SetStringField(TEXT("keyLight"), Key ? Key->GetActorNameOrLabel() : FString());
  int32 Shadowed = 0;
  for (const FLocal &L : O.Lights) {
    Shadowed += L.bShadowed;
  }
  const TSharedPtr<FJsonObject> Lights = MakeShared<FJsonObject>();
  Lights->SetNumberField(TEXT("points"), Points.At.Num());
  Lights->SetNumberField(TEXT("lightsInView"), O.Lights.Num());
  Lights->SetNumberField(TEXT("shadowed"), Shadowed);
  Lights->SetNumberField(TEXT("maxOverlap"), O.Max);
  Lights->SetNumberField(TEXT("pointsOverBudget"), O.Over);
  Lights->SetNumberField(TEXT("budget"), Spec.ShadowBudget);
  Lights->SetBoolField(TEXT("megaLights"), bMega);
  Out->SetObjectField(TEXT("lights"), Lights);
  Out->SetObjectField(TEXT("rules"), R.Rules);
  if (Looks) {
    Out->SetObjectField(TEXT("looks"), Looks);
  }
  Out->SetArrayField(TEXT("violations"), R.Violations);
  if (!bRenders) {
    Out->SetStringField(TEXT("why"), TEXT("this editor does not render (-nullrhi): the shafts and the lights in view were not measured"));
  }
  return Out;
}
} // namespace McpVolumetricLighting
